//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
// Comprehensive C++20 unit tests for FluxRTC standard Annex-B NALU handling,
// parameter-set caching, SEI preservation, multi-slice RTP marker bits,
// H.264/H.265 RTP push -> pull roundtrip, and keyframe detection.
//
#include <fluxrtc/fluxrtc.hpp>
#include <internal/rtc/FluxPeerConnection.h>
#include <internal/video/FluxMeta.h>
#include <internal/video/FluxNalu.h>

#include <internal/rtc/FluxPacketBatch.h>
#include <push/FluxPushDataSession.h>
#include <rtc/FluxPullTrackH264.h>
#include <rtc/FluxPullTrackH265.h>
#include <rtc/FluxRtcRtcp.h>
#include <rtp/FluxRtpHeader.h>
#include <rtp/FluxRtpPacket.h>

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <vector>

#define FLUX_CHECK(cond)                                                                      \
    do {                                                                                      \
        if (!(cond)) {                                                                        \
            std::cerr << "[FAIL] " << __FILE__ << ":" << __LINE__ << ": " #cond << "\n";      \
            std::abort();                                                                     \
        }                                                                                     \
    } while (0)

// Minimal stubs for core symbols not linked into this standalone RTP/NALU unit test.
FluxRtcContext::~FluxRtcContext() = default;

static int g_pli_count = 0;
int32_t flux_send_rtcp_fb_pli(FluxRtcContext* /*context*/, uint32_t /*ssrc*/) {
    ++g_pli_count;
    return Flux_Ok;
}

namespace {

using ByteVec = std::vector<uint8_t>;

void appendStartCode4(ByteVec& out) {
    out.insert(out.end(), {0x00, 0x00, 0x00, 0x01});
}

void appendStartCode3(ByteVec& out) {
    out.insert(out.end(), {0x00, 0x00, 0x01});
}

void appendNalu(ByteVec& out, const ByteVec& nalu, bool use3Byte = false) {
    if (use3Byte) appendStartCode3(out);
    else appendStartCode4(out);
    out.insert(out.end(), nalu.begin(), nalu.end());
}

ByteVec makePatternNalu(uint8_t headerByte0, size_t payloadLen, uint8_t seed) {
    ByteVec v;
    v.reserve(1 + payloadLen);
    v.push_back(headerByte0);
    for (size_t i = 0; i < payloadLen; ++i) {
        // Avoid accidental 0x00 0x00 0x01 inside synthetic test payload
        v.push_back(static_cast<uint8_t>(0x10 + ((seed + i) % 0xE0)));
    }
    return v;
}

ByteVec makeHevcNalu(uint8_t naluType, uint8_t headerByte1, size_t payloadLen, uint8_t seed) {
    ByteVec v;
    v.reserve(2 + payloadLen);
    v.push_back(static_cast<uint8_t>((naluType & 0x3F) << 1));
    v.push_back(headerByte1);
    for (size_t i = 0; i < payloadLen; ++i) {
        v.push_back(static_cast<uint8_t>(0x10 + ((seed + i) % 0xE0)));
    }
    return v;
}

struct DecodedRtp {
    FluxRtpHeader header{};
    ByteVec payload;
    ByteVec raw;
};

std::vector<DecodedRtp> drainPushData(fluxrtc::PacketizedMedia media) {
    FLUX_CHECK(static_cast<bool>(media));
    std::vector<DecodedRtp> out;
    const auto& batch = media.batch;
    FLUX_CHECK(batch != nullptr);
    out.reserve(batch->slices.size());
    for (const auto& slice : batch->slices) {
        FLUX_CHECK(static_cast<size_t>(slice.offset) + slice.length <= batch->storage.size());
        DecodedRtp item;
        const uint8_t* ptr = batch->storage.data() + slice.offset;
        item.raw.assign(ptr, ptr + slice.length);
        fluxrtc::ByteBuffer buf{};
        buf.reset(reinterpret_cast<char*>(item.raw.data()), static_cast<int32_t>(item.raw.size()));
        int32_t err = item.header.decode(buf);
        FLUX_CHECK(err == Flux_Ok);
        int32_t left = buf.left();
        FLUX_CHECK(left > 0);
        item.payload.assign(reinterpret_cast<uint8_t*>(buf.head()), reinterpret_cast<uint8_t*>(buf.head()) + left);
        out.push_back(std::move(item));
    }
    return out;
}

struct ReceivedFrame {
    int32_t frametype{0};
    int32_t mediaType{0};
    int64_t pts{0};
    ByteVec data;
};

struct PullCollector {
    std::vector<ReceivedFrame> frames;
};

void initDummyPullContext(FluxRtcContext& ctx, FluxPeerInfo& info, FluxPeerCallback& cb, PullCollector& collector) {
    std::memset(&info, 0, sizeof(info));
    cb = FluxPeerCallback{};
    info.uid = 42;
    cb.recvCallback.receiveVideo = [&collector](FluxFrame* frame) {
        ReceivedFrame rf;
        rf.frametype = frame->frametype;
        rf.mediaType = frame->mediaType;
        rf.pts = frame->pts;
        rf.data.assign(frame->payload, frame->payload + frame->nb);
        collector.frames.push_back(std::move(rf));
    };
    ctx.peerInfo = &info;
    ctx.peerCallback = &cb;
}

// ---------------------------------------------------------------------------
// Test 1: AnnexBScanner + fluxrtc::meta::createH264 / H265 (mixed 3/4-byte start codes + AUD/SEI)
// ---------------------------------------------------------------------------
void testAnnexBScannerAndMeta() {
    const ByteVec aud = {0x09, 0xF0};
    const ByteVec sei = makePatternNalu(0x06, 20, 0x11);
    const ByteVec sps = makePatternNalu(0x67, 25, 0x22);
    const ByteVec pps = makePatternNalu(0x68, 8, 0x33);
    const ByteVec idr = makePatternNalu(0x65, 50, 0x44);

    ByteVec frame;
    appendNalu(frame, aud, true);   // 3-byte start code
    appendNalu(frame, sei, false);  // 4-byte start code
    appendNalu(frame, sps, true);   // 3-byte start code
    appendNalu(frame, pps, false);  // 4-byte start code
    appendNalu(frame, idr, true);   // 3-byte start code

    fluxrtc::AnnexBScanner scanner(frame);
    auto nalus = scanner.collectAll();
    FLUX_CHECK(nalus.size() == 5);
    FLUX_CHECK(nalus[0].startCodeLen == 3 && nalus[0].h264Type() == FluxAvcNaluTypeAccessUnitDelimiter);
    FLUX_CHECK(nalus[1].startCodeLen == 4 && nalus[1].h264Type() == FluxAvcNaluTypeSEI);
    FLUX_CHECK(nalus[2].startCodeLen == 3 && nalus[2].h264Type() == FluxAvcNaluTypeSPS);
    FLUX_CHECK(nalus[3].startCodeLen == 4 && nalus[3].h264Type() == FluxAvcNaluTypePPS);
    FLUX_CHECK(nalus[4].startCodeLen == 3 && nalus[4].h264Type() == FluxAvcNaluTypeIDR);
    FLUX_CHECK(std::equal(nalus[2].payload.begin(), nalus[2].payload.end(), sps.begin(), sps.end()));
    FLUX_CHECK(std::equal(nalus[3].payload.begin(), nalus[3].payload.end(), pps.begin(), pps.end()));

    FluxH2645Conf conf{};
    FLUX_CHECK(fluxrtc::meta::createH264(&conf, frame.data(), static_cast<int32_t>(frame.size())) == Flux_Ok);
    FLUX_CHECK(conf.spsLen == static_cast<int32_t>(sps.size()));
    FLUX_CHECK(conf.ppsLen == static_cast<int32_t>(pps.size()));
    FLUX_CHECK(std::memcmp(conf.sps, sps.data(), sps.size()) == 0);
    FLUX_CHECK(std::memcmp(conf.pps, pps.data(), pps.size()) == 0);
    FLUX_CHECK(static_cast<int32_t>(nalus[4].startCodePos) == fluxrtc::nalu::findH264KeyframePos(frame.data(), static_cast<int32_t>(frame.size())));

    // H.265 with AUD + Prefix SEI before VPS/SPS/PPS + CRA(21)
    const ByteVec h5Aud = makeHevcNalu(FLUX_NAL_UNIT_ACCESS_UNIT_DELIMITER, 0x01, 1, 0x01);
    const ByteVec h5Sei = makeHevcNalu(FLUX_NAL_UNIT_SEI, 0x01, 16, 0x02);
    const ByteVec h5Vps = makeHevcNalu(FLUX_NAL_UNIT_VPS, 0x01, 22, 0x03);
    const ByteVec h5Sps = makeHevcNalu(FLUX_NAL_UNIT_SPS, 0x01, 30, 0x04);
    const ByteVec h5Pps = makeHevcNalu(FLUX_NAL_UNIT_PPS, 0x01, 10, 0x05);
    const ByteVec h5Cra = makeHevcNalu(FLUX_NAL_UNIT_CODED_SLICE_CRA, 0x01, 40, 0x06);

    ByteVec frame5;
    appendNalu(frame5, h5Aud, true);
    appendNalu(frame5, h5Sei, true);
    appendNalu(frame5, h5Vps, false);
    appendNalu(frame5, h5Sps, true);
    appendNalu(frame5, h5Pps, false);
    appendNalu(frame5, h5Cra, true);

    FluxH2645Conf conf5{};
    FLUX_CHECK(fluxrtc::meta::createH265(&conf5, frame5.data(), static_cast<int32_t>(frame5.size())) == Flux_Ok);
    FLUX_CHECK(conf5.vpsLen == static_cast<int32_t>(h5Vps.size()));
    FLUX_CHECK(conf5.spsLen == static_cast<int32_t>(h5Sps.size()));
    FLUX_CHECK(conf5.ppsLen == static_cast<int32_t>(h5Pps.size()));
    FLUX_CHECK(std::memcmp(conf5.vps, h5Vps.data(), h5Vps.size()) == 0);
    FLUX_CHECK(std::memcmp(conf5.sps, h5Sps.data(), h5Sps.size()) == 0);
    FLUX_CHECK(std::memcmp(conf5.pps, h5Pps.data(), h5Pps.size()) == 0);
    FLUX_CHECK(fluxrtc::nalu::findH265KeyframePos(frame5.data(), static_cast<int32_t>(frame5.size())) > 0);

    std::cout << "[PASS] testAnnexBScannerAndMeta\n";
}

// ---------------------------------------------------------------------------
// Test 2: H.264 Push -> RTP -> Pull roundtrip
//   - Standalone config frame (SPS + PPS): caches silently, 0 RTP packets, does not pollute pacer clock
//   - Multi-slice IDR + AUD + Prefix SEI + Suffix SEI (without SPS/PPS, without frametype set)
//   - P-frame with 3-byte start code + SEI + large FU-A slice
// ---------------------------------------------------------------------------
void testH264Roundtrip() {
    fluxrtc::MediaPacer pacer;
    FLUX_CHECK(pacer.initVideo(fluxrtc::VideoCodec::H264, 1024).ok());

    FluxRtcContext ctx{};
    FluxPeerInfo info{};
    FluxPeerCallback cb{};
    PullCollector collector;
    initDummyPullContext(ctx, info, cb, collector);

    FluxPullTrackH264 pullTrack{};
    flux_create_pullTrackH264(&ctx, &pullTrack);

    const ByteVec sps = makePatternNalu(0x67, 24, 0x10);
    const ByteVec pps = makePatternNalu(0x68, 8, 0x20);
    const ByteVec aud = {0x09, 0x10};
    const ByteVec prefixSei = makePatternNalu(0x06, 32, 0x30);
    const ByteVec idrSlice1 = makePatternNalu(0x65, 300, 0x40);    // Single NALU
    const ByteVec idrSlice2 = makePatternNalu(0x65, 3200, 0x50);   // FU-A (3 fragments)
    const ByteVec suffixSei = makePatternNalu(0x06, 18, 0x60);

    // 1. Standalone config-only frame (pts = 0)
    ByteVec configOnly;
    appendNalu(configOnly, sps, true);
    appendNalu(configOnly, pps, false);
    auto cfgPush = pacer.packetizeVideo(configOnly, 0);
    FLUX_CHECK(static_cast<bool>(cfgPush));
    auto cfgPkts = drainPushData(cfgPush);
    FLUX_CHECK(cfgPkts.empty()); // 0 RTP packets emitted, safely cached!

    // 2. IDR frame (no SPS/PPS attached, mixed 3/4-byte start codes)
    ByteVec idrFrame;
    appendNalu(idrFrame, aud, true);
    appendNalu(idrFrame, prefixSei, true);
    appendNalu(idrFrame, idrSlice1, false);
    appendNalu(idrFrame, idrSlice2, true);
    appendNalu(idrFrame, suffixSei, false);

    // Verify raw FluxPacer also leaves caller's FluxFrame completely untouched
    {
        FluxPacer rawPacer;
        FLUX_CHECK(rawPacer.initVideo(Flux_VED_H264, 1024) == Flux_Ok);
        FluxFrame rawInput{};
        rawInput.payload = idrFrame.data();
        rawInput.nb = static_cast<int32_t>(idrFrame.size());
        rawInput.pts = 1000000;
        rawInput.frametype = 0;
        FLUX_CHECK(rawPacer.getVideoData(&rawInput) != nullptr);
        FLUX_CHECK(rawInput.payload == idrFrame.data());
        FLUX_CHECK(rawInput.nb == static_cast<int32_t>(idrFrame.size()));
        FLUX_CHECK(rawInput.pts == 1000000);
    }

    auto idrPush = pacer.packetizeVideo(idrFrame, 1000000);
    FLUX_CHECK(static_cast<bool>(idrPush));

    auto idrPkts = drainPushData(idrPush);
    // Expected packets: 1 STAP-A + 1 prefixSei + 1 idrSlice1 + 3 FU-A(idrSlice2) + 1 suffixSei = 7
    FLUX_CHECK(idrPkts.size() == 7);
    FLUX_CHECK((idrPkts[0].payload[0] & kNalTypeMask) == kStapA);
    uint32_t idrTs = idrPkts[0].header.timestamp;
    for (size_t i = 0; i < idrPkts.size(); ++i) {
        FLUX_CHECK(idrPkts[i].header.timestamp == idrTs);
        bool expectedMarker = (i == idrPkts.size() - 1);
        FLUX_CHECK((idrPkts[i].header.marker != 0) == expectedMarker);
    }

    // Feed RTP packets into PullTrackH264
    for (auto& pkt : idrPkts) {
        FluxRtpPacket rtp{};
        rtp.header = pkt.header;
        rtp.payload = reinterpret_cast<char*>(pkt.payload.data());
        rtp.nb = static_cast<int32_t>(pkt.payload.size());
        FLUX_CHECK(flux_pulltrackH264_on_rtp(&ctx, &pullTrack, &rtp) == Flux_Ok);
    }

    FLUX_CHECK(collector.frames.size() == 1);
    FLUX_CHECK(collector.frames[0].frametype == FLUX_Frametype_I);
    FLUX_CHECK(collector.frames[0].mediaType == Flux_VED_H264);

    // Expected reassembled Annex-B: SPS + PPS + prefixSei + idrSlice1 + idrSlice2 + suffixSei (AUD stripped)
    ByteVec expectedIdr;
    appendNalu(expectedIdr, sps);
    appendNalu(expectedIdr, pps);
    appendNalu(expectedIdr, prefixSei);
    appendNalu(expectedIdr, idrSlice1);
    appendNalu(expectedIdr, idrSlice2);
    appendNalu(expectedIdr, suffixSei);
    FLUX_CHECK(collector.frames[0].data == expectedIdr);

    // 3. P-frame with 3-byte start code + SEI + large P-slice (FU-A)
    const ByteVec pSei = makePatternNalu(0x06, 24, 0x70);
    const ByteVec pSlice = makePatternNalu(0x41, 2800, 0x80);
    ByteVec pFrame;
    appendNalu(pFrame, pSei, true);
    appendNalu(pFrame, pSlice, true);

    auto pPush = pacer.packetizeVideo(pFrame, 1033333); // +33.3ms
    auto pPkts = drainPushData(pPush);
    FLUX_CHECK(pPkts.size() == 4); // 1 SEI + 3 FU-A
    FLUX_CHECK(pPkts[0].header.timestamp > idrTs);
    for (size_t i = 0; i < pPkts.size(); ++i) {
        bool expectedMarker = (i == pPkts.size() - 1);
        FLUX_CHECK((pPkts[i].header.marker != 0) == expectedMarker);
    }

    for (auto& pkt : pPkts) {
        FluxRtpPacket rtp{};
        rtp.header = pkt.header;
        rtp.payload = reinterpret_cast<char*>(pkt.payload.data());
        rtp.nb = static_cast<int32_t>(pkt.payload.size());
        FLUX_CHECK(flux_pulltrackH264_on_rtp(&ctx, &pullTrack, &rtp) == Flux_Ok);
    }

    FLUX_CHECK(collector.frames.size() == 2);
    FLUX_CHECK(collector.frames[1].frametype == FLUX_Frametype_P);
    ByteVec expectedP;
    appendNalu(expectedP, pSei);
    appendNalu(expectedP, pSlice);
    FLUX_CHECK(collector.frames[1].data == expectedP);

    flux_destroy_pullTrackH264(&pullTrack);
    std::cout << "[PASS] testH264Roundtrip\n";
}

// ---------------------------------------------------------------------------
// Test 3: H.265 (HEVC) Push -> RTP -> Pull roundtrip
//   - Standalone VPS+SPS+PPS config frame -> cached, 0 packets
//   - AP(48) second header byte == 0x01 (RFC 7798 TID >= 1)
//   - FU(49) preserves non-default TID=2 in header byte 1
//   - Multi-slice IDR + Prefix SEI(39) + Suffix SEI(40) + AUD(35)
//   - P-frame (TRAIL_R=1) FU roundtrip
// ---------------------------------------------------------------------------
void testH265Roundtrip() {
    fluxrtc::MediaPacer pacer;
    FLUX_CHECK(pacer.initVideo(fluxrtc::VideoCodec::H265, 1024).ok());

    FluxRtcContext ctx{};
    FluxPeerInfo info{};
    FluxPeerCallback cb{};
    PullCollector collector;
    initDummyPullContext(ctx, info, cb, collector);

    FluxPullTrackH265 pullTrack{};
    flux_create_pullTrackH265(&ctx, &pullTrack);

    const ByteVec vps = makeHevcNalu(FLUX_NAL_UNIT_VPS, 0x01, 20, 0x11);
    const ByteVec sps = makeHevcNalu(FLUX_NAL_UNIT_SPS, 0x01, 32, 0x22);
    const ByteVec pps = makeHevcNalu(FLUX_NAL_UNIT_PPS, 0x01, 10, 0x33);
    const ByteVec aud = makeHevcNalu(FLUX_NAL_UNIT_ACCESS_UNIT_DELIMITER, 0x01, 1, 0x44);
    const ByteVec preSei = makeHevcNalu(FLUX_NAL_UNIT_SEI, 0x01, 28, 0x55);
    const ByteVec idr1 = makeHevcNalu(FLUX_NAL_UNIT_CODED_SLICE_IDR, 0x01, 250, 0x66);
    const ByteVec idr2 = makeHevcNalu(FLUX_NAL_UNIT_CODED_SLICE_IDR, 0x02, 3100, 0x77); // TID = 2!
    const ByteVec sufSei = makeHevcNalu(FLUX_NAL_UNIT_SEI_SUFFIX, 0x01, 14, 0x88);

    // 1. Standalone config frame
    ByteVec cfg;
    appendNalu(cfg, vps, true);
    appendNalu(cfg, sps, true);
    appendNalu(cfg, pps, false);
    auto cfgPkts = drainPushData(pacer.packetizeVideo(cfg, 0));
    FLUX_CHECK(cfgPkts.empty());

    // 2. Multi-slice IDR with AUD + Prefix/Suffix SEI
    ByteVec idrFrame;
    appendNalu(idrFrame, aud, true);
    appendNalu(idrFrame, preSei, false);
    appendNalu(idrFrame, idr1, true);
    appendNalu(idrFrame, idr2, false);
    appendNalu(idrFrame, sufSei, true);

    auto idrPkts = drainPushData(pacer.packetizeVideo(idrFrame, 2000000));
    FLUX_CHECK(idrPkts.size() == 7); // 1 AP + 1 preSei + 1 idr1 + 3 FU(idr2) + 1 sufSei

    // Verify RFC 7798 AP(48) header: byte0 = 48<<1, byte1 = 0x01 (TID >= 1!)
    FLUX_CHECK(FLUX_HEVC_NALU_TYPE(idrPkts[0].payload[0]) == H265_kStapA);
    FLUX_CHECK((idrPkts[0].payload[1] & 0x07) >= 1);

    // Verify FU(49) preserves TID=2 from idr2[1]
    FLUX_CHECK(FLUX_HEVC_NALU_TYPE(idrPkts[3].payload[0]) == H265_kFuA);
    FLUX_CHECK(idrPkts[3].payload[1] == 0x02);

    for (size_t i = 0; i < idrPkts.size(); ++i) {
        bool expectedMarker = (i == idrPkts.size() - 1);
        FLUX_CHECK((idrPkts[i].header.marker != 0) == expectedMarker);
    }

    for (auto& pkt : idrPkts) {
        FluxRtpPacket rtp{};
        rtp.header = pkt.header;
        rtp.payload = reinterpret_cast<char*>(pkt.payload.data());
        rtp.nb = static_cast<int32_t>(pkt.payload.size());
        FLUX_CHECK(flux_pulltrackH265_on_rtp(&ctx, &pullTrack, &rtp) == Flux_Ok);
    }

    FLUX_CHECK(collector.frames.size() == 1);
    FLUX_CHECK(collector.frames[0].frametype == FLUX_Frametype_I);
    FLUX_CHECK(collector.frames[0].mediaType == Flux_VED_H265);

    ByteVec expectedIdr;
    appendNalu(expectedIdr, vps);
    appendNalu(expectedIdr, sps);
    appendNalu(expectedIdr, pps);
    appendNalu(expectedIdr, preSei);
    appendNalu(expectedIdr, idr1);
    appendNalu(expectedIdr, idr2);
    appendNalu(expectedIdr, sufSei);
    FLUX_CHECK(collector.frames[0].data == expectedIdr);

    // 3. P-frame (TRAIL_R) fragmented via FU
    const ByteVec pSlice = makeHevcNalu(FLUX_NAL_UNIT_CODED_SLICE_TRAIL_R, 0x01, 2900, 0x99);
    ByteVec pFrame;
    appendNalu(pFrame, pSlice, true);
    auto pPkts = drainPushData(pacer.packetizeVideo(pFrame, 2033333));
    FLUX_CHECK(pPkts.size() == 3);
    for (auto& pkt : pPkts) {
        FluxRtpPacket rtp{};
        rtp.header = pkt.header;
        rtp.payload = reinterpret_cast<char*>(pkt.payload.data());
        rtp.nb = static_cast<int32_t>(pkt.payload.size());
        FLUX_CHECK(flux_pulltrackH265_on_rtp(&ctx, &pullTrack, &rtp) == Flux_Ok);
    }
    FLUX_CHECK(collector.frames.size() == 2);
    FLUX_CHECK(collector.frames[1].frametype == FLUX_Frametype_P);

    ByteVec expectedP;
    appendNalu(expectedP, pSlice);
    FLUX_CHECK(collector.frames[1].data == expectedP);

    flux_destroy_pullTrackH265(&pullTrack);
    std::cout << "[PASS] testH265Roundtrip\n";
}

// ---------------------------------------------------------------------------
// Test 4: Pull-side keyframe detection for standalone FU-A H.264 IDR and FU H.265 CRA
// ---------------------------------------------------------------------------
void testPullStandaloneFuKeyframes() {
    // H.264 standalone FU-A IDR (no preceding STAP-A)
    {
        fluxrtc::MediaPacer pacer;
        FLUX_CHECK(pacer.initVideo(fluxrtc::VideoCodec::H264, 256).ok());
        const ByteVec bigIdr = makePatternNalu(0x65, 2800, 0xA1);
        ByteVec frame;
        appendNalu(frame, bigIdr);
        auto pkts = drainPushData(pacer.packetizeVideo(frame, 3000000));
        FLUX_CHECK(pkts.size() == 3); // no STAP-A since no SPS/PPS was fed yet

        FluxRtcContext ctx{};
        FluxPeerInfo info{};
        FluxPeerCallback cb{};
        PullCollector collector;
        initDummyPullContext(ctx, info, cb, collector);
        FluxPullTrackH264 pullTrack{};
        flux_create_pullTrackH264(&ctx, &pullTrack);

        for (auto& pkt : pkts) {
            FluxRtpPacket rtp{};
            rtp.header = pkt.header;
            rtp.payload = reinterpret_cast<char*>(pkt.payload.data());
            rtp.nb = static_cast<int32_t>(pkt.payload.size());
            FLUX_CHECK(flux_pulltrackH264_on_rtp(&ctx, &pullTrack, &rtp) == Flux_Ok);
        }
        FLUX_CHECK(collector.frames.size() == 1);
        FLUX_CHECK(collector.frames[0].frametype == FLUX_Frametype_I);
        FLUX_CHECK(collector.frames[0].data == frame);
        flux_destroy_pullTrackH264(&pullTrack);
    }

    // H.265 standalone FU CRA (no preceding AP)
    {
        fluxrtc::MediaPacer pacer;
        FLUX_CHECK(pacer.initVideo(fluxrtc::VideoCodec::H265, 256).ok());
        const ByteVec bigCra = makeHevcNalu(FLUX_NAL_UNIT_CODED_SLICE_CRA, 0x01, 2800, 0xB2);
        ByteVec frame;
        appendNalu(frame, bigCra);
        auto pkts = drainPushData(pacer.packetizeVideo(frame, 4000000));
        FLUX_CHECK(pkts.size() == 3);

        FluxRtcContext ctx{};
        FluxPeerInfo info{};
        FluxPeerCallback cb{};
        PullCollector collector;
        initDummyPullContext(ctx, info, cb, collector);
        FluxPullTrackH265 pullTrack{};
        flux_create_pullTrackH265(&ctx, &pullTrack);

        for (auto& pkt : pkts) {
            FluxRtpPacket rtp{};
            rtp.header = pkt.header;
            rtp.payload = reinterpret_cast<char*>(pkt.payload.data());
            rtp.nb = static_cast<int32_t>(pkt.payload.size());
            FLUX_CHECK(flux_pulltrackH265_on_rtp(&ctx, &pullTrack, &rtp) == Flux_Ok);
        }
        FLUX_CHECK(collector.frames.size() == 1);
        FLUX_CHECK(collector.frames[0].frametype == FLUX_Frametype_I);
        FLUX_CHECK(collector.frames[0].data == frame);
        flux_destroy_pullTrackH265(&pullTrack);
    }

    std::cout << "[PASS] testPullStandaloneFuKeyframes\n";
}

} // namespace

int main() {
    testAnnexBScannerAndMeta();
    testH264Roundtrip();
    testH265Roundtrip();
    testPullStandaloneFuKeyframes();
    std::cout << "All FluxRTC Annex-B H.264/H.265 roundtrip tests PASSED!\n";
    return 0;
}
