//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
// Regression unit tests covering:
//   1. 1-to-N fan-out via MediaPacer + immutable PacketizedMedia + per-connection O(1) NACK
//      (concurrent multi-thread send + NACK after MediaPacer destruction).
//   2. FluxRtcTwcc::decode boundary checks, runLen==0/underflow protection, 64-bit referenceTime,
//      INT16_MIN (-32768) delta handling, and 1-bit/2-bit status vector bit ordering.
//   3. H.264 & H.265 pull-track pre-keyframe PLI throttling and orphan P-frame drop.
//

#include <fluxrtc/pacer.hpp>

#include <ice/FluxRtcSocket.h>
#include <internal/rtc/FluxPacketBatch.h>
#include <internal/util/buffer/FluxBuffer.h>
#include <internal/util/sys/FluxEndian.h>
#include <internal/ssl/FluxSsl.h>
#include <internal/util/sys/FluxSRtp.h>
#include <rtc/FluxPullTrackH264.h>
#include <rtc/FluxPullTrackH265.h>
#include <rtc/FluxPushStream.h>
#include <rtc/FluxRtcContext.h>
#include <rtc/FluxRtcTwcc.h>
#include <rtp/FluxRtcpNack.h>
#include <rtp/FluxRtcpTWCC.h>
#include <rtp/FluxRtpHeader.h>
#include <rtp/FluxRtpPacket.h>

#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace {

int g_failures = 0;

#define FLUX_CHECK(cond)                                                                         \
    do {                                                                                         \
        if (!(cond)) {                                                                           \
            std::fprintf(stderr, "[FAIL] %s:%d: %s\n", __FILE__, __LINE__, #cond);               \
            ++g_failures;                                                                        \
        }                                                                                        \
    } while (0)

using ByteVec = std::vector<uint8_t>;

void appendNalu(ByteVec& out, const ByteVec& nalu) {
    out.push_back(0x00);
    out.push_back(0x00);
    out.push_back(0x00);
    out.push_back(0x01);
    out.insert(out.end(), nalu.begin(), nalu.end());
}

ByteVec makePatternNalu(uint8_t headerByte, size_t bodyLen, uint8_t seed) {
    ByteVec v;
    v.reserve(1 + bodyLen);
    v.push_back(headerByte);
    for (size_t i = 0; i < bodyLen; ++i) {
        v.push_back(static_cast<uint8_t>(seed + (i & 0xFF)));
    }
    return v;
}

ByteVec makeHevcNalu(uint8_t naluType, size_t bodyLen, uint8_t seed) {
    ByteVec v;
    v.reserve(2 + bodyLen);
    v.push_back(static_cast<uint8_t>((naluType & 0x3Fu) << 1));
    v.push_back(0x01); // temporal_id_plus1 = 1
    for (size_t i = 0; i < bodyLen; ++i) {
        v.push_back(static_cast<uint8_t>(seed + (i & 0xFF)));
    }
    return v;
}

struct PeerSendHarness {
    FluxPeerInfo peerInfo{};
    FluxPeerCallback peerCallback{};
    FluxRtcContext ctx{};
    FluxRtcSocket sock{};
    fluxrtc::SrtpSession senderSrtp{};
    fluxrtc::SrtpSession receiverSrtp{};
    std::unique_ptr<FluxRtcPush> push;

    std::mutex capMutex;
    std::vector<ByteVec> capturedWire;

    PeerSendHarness(uint32_t audioSsrc, uint32_t videoSsrc, uint8_t keySeed, FluxVideoCodec codec) {
        std::array<uint8_t, 30> txKey{};
        std::array<uint8_t, 30> rxKey{};
        for (size_t i = 0; i < 30; ++i) {
            txKey[i] = static_cast<uint8_t>(keySeed + i);
            rxKey[i] = static_cast<uint8_t>(keySeed + 0x40 + i);
        }
        FLUX_CHECK(senderSrtp.init(rxKey, txKey) == Flux_Ok);
        FLUX_CHECK(receiverSrtp.init(txKey, rxKey) == Flux_Ok);

        sock.setWriteHook([this](char* data, int32_t nb) -> int32_t {
            if (data == nullptr || nb <= 0) {
                return ERROR_RTC_SOCKET;
            }
            std::scoped_lock lock(capMutex);
            capturedWire.emplace_back(reinterpret_cast<const uint8_t*>(data),
                                      reinterpret_cast<const uint8_t*>(data) + nb);
            return Flux_Ok;
        });

        peerInfo.uid = static_cast<int32_t>(videoSsrc & 0x7FFF);
        ctx.peerInfo = &peerInfo;
        ctx.peerCallback = &peerCallback;
        ctx.sock = &sock;
        ctx.srtp = &senderSrtp;
        ctx.videoEncodeCodec = codec;
        ctx.h264PayloadType = 102;
        ctx.h265PayloadType = 126;
        ctx.audioPayloadType = 111;

        push = std::make_unique<FluxRtcPush>(audioSsrc, videoSsrc);
    }

    ~PeerSendHarness() {
        ctx.sock = nullptr;
        ctx.srtp = nullptr;
        ctx.peerInfo = nullptr;
        ctx.peerCallback = nullptr;
    }

    std::vector<ByteVec> decryptCapturedRtp() {
        std::vector<ByteVec> plain;
        std::scoped_lock lock(capMutex);
        plain.reserve(capturedWire.size());
        for (const auto& wire : capturedWire) {
            ByteVec buf = wire;
            int32_t len = static_cast<int32_t>(buf.size());
            const int32_t err = receiverSrtp.unprotectRtp(buf.data(), &len);
            FLUX_CHECK(err == Flux_Ok);
            if (err == Flux_Ok && len > 0) {
                buf.resize(static_cast<size_t>(len));
                plain.push_back(std::move(buf));
            }
        }
        return plain;
    }

    size_t capturedCount() {
        std::scoped_lock lock(capMutex);
        return capturedWire.size();
    }
};

// ---------------------------------------------------------------------------
// 1. 1-to-N fan-out (concurrent) + NACK isolation after MediaPacer destruction
// ---------------------------------------------------------------------------
void testFanOutAndNackIsolation() {
    fluxrtc::ssl::initSrtp();

    auto pacer = std::make_unique<fluxrtc::MediaPacer>();
    FLUX_CHECK(pacer->initVideo(fluxrtc::VideoCodec::H264, 512).ok());
    FLUX_CHECK(pacer->initAudio(fluxrtc::AudioCodec::Opus, 48000, 2).ok());

    // Parameter-set-only config frame: valid batch with 0 packets.
    ByteVec cfgOnly;
    appendNalu(cfgOnly, makePatternNalu(0x67, 20, 0x11));
    appendNalu(cfgOnly, makePatternNalu(0x68, 8, 0x22));
    auto cfgMedia = pacer->packetizeVideo(cfgOnly, 0);
    FLUX_CHECK(static_cast<bool>(cfgMedia));
    FLUX_CHECK(cfgMedia.packetCount() == 0);

    // Large multi-packet IDR keyframe (~4500 bytes => STAP-A + multiple FU-A packets).
    ByteVec idrFrame;
    appendNalu(idrFrame, makePatternNalu(0x65, 4500, 0x33));
    auto videoMedia = pacer->packetizeVideo(idrFrame, 1'000'000);
    FLUX_CHECK(static_cast<bool>(videoMedia));
    const size_t expectedVideoPkts = videoMedia.packetCount();
    FLUX_CHECK(expectedVideoPkts >= 5);

    // Encoded audio frame for 1-to-N audio fan-out.
    ByteVec opusPayload(64, 0x5A);
    auto audioMedia = pacer->packetizeAudio(opusPayload, 1'020'000);
    FLUX_CHECK(static_cast<bool>(audioMedia));
    FLUX_CHECK(audioMedia.packetCount() == 1);

    // 3 independent connections with distinct SSRCs and SRTP keys.
    constexpr std::array<uint32_t, 3> kVideoSsrcs = {0x11110001u, 0x22220002u, 0x33330003u};
    constexpr std::array<uint32_t, 3> kAudioSsrcs = {0x1111A001u, 0x2222A002u, 0x3333A003u};

    std::vector<std::unique_ptr<PeerSendHarness>> peers;
    for (size_t i = 0; i < 3; ++i) {
        peers.push_back(std::make_unique<PeerSendHarness>(
            kAudioSsrcs[i], kVideoSsrcs[i], static_cast<uint8_t>(0x10 + i * 0x20), Flux_VED_H264));
    }

    // Fan out concurrently across 3 threads using the exact same immutable PacketizedMedia!
    std::vector<std::thread> workers;
    for (size_t i = 0; i < 3; ++i) {
        workers.emplace_back([&, i]() {
            FLUX_CHECK(peers[i]->push->onVideo(&peers[i]->ctx, videoMedia.batch) == Flux_Ok);
            FLUX_CHECK(peers[i]->push->onAudio(&peers[i]->ctx, audioMedia.batch) == Flux_Ok);
        });
    }
    for (auto& t : workers) {
        t.join();
    }

    // Verify all 3 peers received every video packet + audio packet with their own SSRCs.
    std::vector<uint16_t> videoSeqs;
    std::vector<ByteVec> refVideoPayloads;
    uint16_t audioSeq = 0;

    for (size_t i = 0; i < 3; ++i) {
        auto decrypted = peers[i]->decryptCapturedRtp();
        FLUX_CHECK(decrypted.size() == expectedVideoPkts + 1);

        std::vector<uint16_t> peerVideoSeqs;
        for (size_t p = 0; p < expectedVideoPkts; ++p) {
            FluxRtpHeader hdr{};
            fluxrtc::ByteBuffer bb;
            bb.reset(reinterpret_cast<char*>(decrypted[p].data()), static_cast<int32_t>(decrypted[p].size()));
            FLUX_CHECK(hdr.decode(bb) == Flux_Ok);
            FLUX_CHECK(hdr.ssrc == kVideoSsrcs[i]);
            FLUX_CHECK(hdr.payload_type == 102);
            peerVideoSeqs.push_back(hdr.sequence);

            ByteVec payload(reinterpret_cast<const uint8_t*>(bb.head()),
                            reinterpret_cast<const uint8_t*>(bb.head()) + bb.left());
            if (i == 0) {
                refVideoPayloads.push_back(std::move(payload));
            } else {
                FLUX_CHECK(payload == refVideoPayloads[p]);
            }
        }
        if (i == 0) {
            videoSeqs = peerVideoSeqs;
        } else {
            FLUX_CHECK(peerVideoSeqs == videoSeqs);
        }

        // Verify audio packet
        FluxRtpHeader ahdr{};
        fluxrtc::ByteBuffer abb;
        abb.reset(reinterpret_cast<char*>(decrypted.back().data()), static_cast<int32_t>(decrypted.back().size()));
        FLUX_CHECK(ahdr.decode(abb) == Flux_Ok);
        FLUX_CHECK(ahdr.ssrc == kAudioSsrcs[i]);
        FLUX_CHECK(ahdr.payload_type == 111);
        audioSeq = ahdr.sequence;
    }

    // Destroy MediaPacer AND drop local PacketizedMedia handles completely!
    // Each peer's NACK ring holds its own shared_ptr<const PacketBatch> so NACK must remain valid.
    pacer.reset();
    videoMedia = {};
    audioMedia = {};

    // Trigger O(1) NACK retransmissions on every peer after MediaPacer destruction.
    for (size_t i = 0; i < 3; ++i) {
        const size_t beforeCount = peers[i]->capturedCount();

        FluxRtcpCommon rtcp{};
        fluxrtc::rtcp::initNack(rtcp, kVideoSsrcs[i]);
        rtcp.nack->mediaSsrc = kVideoSsrcs[i];
        rtcp.nack->addSn(videoSeqs.front());
        rtcp.nack->addSn(videoSeqs.back());
        rtcp.nack->addSn(static_cast<uint16_t>(videoSeqs.back() + 777)); // cache miss (ignored safely)

        FLUX_CHECK(peers[i]->push->onRtcpNack(&peers[i]->ctx, &rtcp) == Flux_Ok);
        FLUX_CHECK(peers[i]->capturedCount() == beforeCount + 2);
        FLUX_CHECK(peers[i]->ctx.stats.sendStats.nackCount == 2);

        // Also test audio NACK
        FluxRtcpCommon audioRtcp{};
        fluxrtc::rtcp::initNack(audioRtcp, kAudioSsrcs[i]);
        audioRtcp.nack->mediaSsrc = kAudioSsrcs[i];
        audioRtcp.nack->addSn(audioSeq);

        FLUX_CHECK(peers[i]->push->onRtcpNack(&peers[i]->ctx, &audioRtcp) == Flux_Ok);
        FLUX_CHECK(peers[i]->capturedCount() == beforeCount + 3);
        FLUX_CHECK(peers[i]->ctx.stats.sendStats.nackCount == 3);
    }
}

// ---------------------------------------------------------------------------
// 2. FluxRtcTwcc::decode boundary validation, overflow & edge-case tests
// ---------------------------------------------------------------------------
ByteVec makeTwccHeader(uint32_t mediaSsrc, uint16_t baseSn, uint16_t pkcount, uint32_t refTime24, uint8_t fbCount) {
    ByteVec out(12, 0);
    fluxrtc::endian::putBe32(reinterpret_cast<char*>(out.data()), mediaSsrc);
    fluxrtc::endian::putBe16(reinterpret_cast<char*>(out.data() + 4), baseSn);
    fluxrtc::endian::putBe16(reinterpret_cast<char*>(out.data() + 6), pkcount);
    out[8] = static_cast<uint8_t>((refTime24 >> 16) & 0xFFu);
    out[9] = static_cast<uint8_t>((refTime24 >> 8) & 0xFFu);
    out[10] = static_cast<uint8_t>(refTime24 & 0xFFu);
    out[11] = fbCount;
    return out;
}

void appendBe16(ByteVec& out, uint16_t v) {
    out.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
    out.push_back(static_cast<uint8_t>(v & 0xFFu));
}

int32_t decodeTwccBytes(FluxRtcTwcc& twcc, const ByteVec& payload) {
    FluxRtcpCommon comm{};
    if (!payload.empty()) {
        std::memcpy(comm.payload, payload.data(), payload.size());
    }
    comm.payloadLen = static_cast<int32_t>(payload.size());
    return twcc.decode(&comm);
}

void testTwccMalformedAndEdgeCases() {
    FluxRtcTwcc twcc;

    // 1) Null inputs and < 12B truncated payloads
    FLUX_CHECK(twcc.decode(nullptr) == ERROR_RTC_RTCP_CHECK);
    {
        FluxRtcpCommon empty{};
        FLUX_CHECK(twcc.decode(&empty) == ERROR_RTC_RTCP_CHECK);
    }
    {
        ByteVec shortBuf(11, 0);
        FLUX_CHECK(decodeTwccBytes(twcc, shortBuf) == ERROR_RTC_RTCP_CHECK);
    }

    // 2) pkcount == 0 -> Flux_Ok
    {
        auto pkt = makeTwccHeader(0x1234, 10, 0, 100, 1);
        FLUX_CHECK(decodeTwccBytes(twcc, pkt) == Flux_Ok);
    }

    // 3) runLen == 0 -> must reject immediately (no infinite loop!)
    {
        auto pkt = makeTwccHeader(0x1234, 10, 4, 100, 1);
        appendBe16(pkt, 0x2000u); // T=0 (run-length), S=1, runLen=0
        FLUX_CHECK(decodeTwccBytes(twcc, pkt) == ERROR_RTC_RTCP_CHECK);
    }

    // 4) runLen > remainingPackets -> must reject (no uint16_t underflow!)
    {
        auto pkt = makeTwccHeader(0x1234, 10, 3, 100, 1);
        appendBe16(pkt, 0x2005u); // runLen=5 > pkcount=3
        FLUX_CHECK(decodeTwccBytes(twcc, pkt) == ERROR_RTC_RTCP_CHECK);
    }

    // 5) Missing chunk bytes (truncated chunk stream)
    {
        auto pkt = makeTwccHeader(0x1234, 10, 4, 100, 1);
        pkt.push_back(0x20); // only 1 byte of 2-byte chunk
        FLUX_CHECK(decodeTwccBytes(twcc, pkt) == ERROR_RTC_RTCP_CHECK);
    }

    // 6) Truncated 1-byte / 2-byte delta must fail cleanly without mutating session state
    {
        twcc.session.lastReportedSn = 999;
        auto pkt = makeTwccHeader(0x1234, 50, 2, 100, 1);
        appendBe16(pkt, 0x2002u); // runLen=2, symbol=1 (small delta, needs 2 bytes)
        pkt.push_back(4);         // only 1 delta byte -> truncated!
        FLUX_CHECK(decodeTwccBytes(twcc, pkt) == ERROR_RTC_RTCP_CHECK);
        FLUX_CHECK(twcc.session.lastReportedSn == 999); // atomic: unmutated!
    }
    {
        auto pkt = makeTwccHeader(0x1234, 50, 1, 100, 1);
        appendBe16(pkt, 0x4001u); // runLen=1, symbol=2 (large delta, needs 2 bytes)
        pkt.push_back(0x01);      // only 1 byte -> truncated!
        FLUX_CHECK(decodeTwccBytes(twcc, pkt) == ERROR_RTC_RTCP_CHECK);
    }

    // 7) Undefined status symbol 3 -> reject
    {
        auto pkt = makeTwccHeader(0x1234, 60, 1, 100, 1);
        appendBe16(pkt, 0x6001u); // T=0, S=3 (undefined), runLen=1
        FLUX_CHECK(decodeTwccBytes(twcc, pkt) == ERROR_RTC_RTCP_CHECK);
    }

    // 8) Large 24-bit referenceTime (exceeds INT32_MAX when multiplied by 64000)
    //    AND recvDelta == -32768 (INT16_MIN, 0x8000) must NOT be treated as lost!
    {
        constexpr uint32_t kBigRef24 = 0xFFFFFFu; // 16777215 * 64000 = 1,073,741,760,000 us
        const int64_t baseRefUs = static_cast<int64_t>(kBigRef24) * kTwccFbTimeMultiplier;
        auto pkt = makeTwccHeader(0x1234, 100, 2, kBigRef24, 2);
        appendBe16(pkt, 0x4002u);       // runLen=2, symbol=2 (2-byte signed delta)
        appendBe16(pkt, 0x8000u);       // -32768 (INT16_MIN)
        appendBe16(pkt, 0x0004u);       // +4

        FLUX_CHECK(decodeTwccBytes(twcc, pkt) == Flux_Ok);
        const int64_t expected0 = baseRefUs + static_cast<int64_t>(-32768) * kTwccFbDeltaUnit;
        const int64_t expected1 = expected0 + static_cast<int64_t>(4) * kTwccFbDeltaUnit;
        FLUX_CHECK(static_cast<int64_t>(twcc.session.twccPackets[FLUX_GET_RECV_BUFFER_INDEX(100)].remoteTs) == expected0);
        FLUX_CHECK(static_cast<int64_t>(twcc.session.twccPackets[FLUX_GET_RECV_BUFFER_INDEX(101)].remoteTs) == expected1);
        FLUX_CHECK(twcc.session.lastReportedSn == 101);
    }

    // 9) 2-bit status vector chunk: [sym=1, sym=0 (lost), sym=2 (-100)]
    {
        constexpr uint32_t kRef24 = 500u;
        const int64_t baseRefUs = static_cast<int64_t>(kRef24) * kTwccFbTimeMultiplier;
        auto pkt = makeTwccHeader(0x1234, 200, 3, kRef24, 3);
        // T=1, S=1 (2-bit): bits 15..14 = 11 (0xC000)
        // i=0 (bits 13..12) = 1 -> 1 << 12
        // i=1 (bits 11..10) = 0 -> 0 << 10
        // i=2 (bits 9..8)   = 2 -> 2 << 8
        const uint16_t vecChunk = static_cast<uint16_t>(0xC000u | (1u << 12) | (0u << 10) | (2u << 8));
        appendBe16(pkt, vecChunk);
        pkt.push_back(10u); // small delta +10 for sn=200
        appendBe16(pkt, static_cast<uint16_t>(static_cast<int16_t>(-100))); // large delta -100 for sn=202

        FLUX_CHECK(decodeTwccBytes(twcc, pkt) == Flux_Ok);
        const int64_t ts200 = baseRefUs + 10 * kTwccFbDeltaUnit;
        const int64_t ts202 = ts200 - 100 * kTwccFbDeltaUnit;
        FLUX_CHECK(static_cast<int64_t>(twcc.session.twccPackets[FLUX_GET_RECV_BUFFER_INDEX(200)].remoteTs) == ts200);
        FLUX_CHECK(static_cast<int64_t>(twcc.session.twccPackets[FLUX_GET_RECV_BUFFER_INDEX(201)].remoteTs) == -1);
        FLUX_CHECK(static_cast<int64_t>(twcc.session.twccPackets[FLUX_GET_RECV_BUFFER_INDEX(202)].remoteTs) == ts202);
    }
}

// ---------------------------------------------------------------------------
// 3. H.264 & H.265 pull-track pre-keyframe PLI throttling
// ---------------------------------------------------------------------------
struct PliCaptureHarness {
    FluxPeerInfo peerInfo{};
    FluxPeerCallback peerCallback{};
    FluxRtcContext ctx{};
    FluxRtcSocket sock{};
    fluxrtc::SrtpSession srtp{};
    int pliPacketsSent = 0;

    PliCaptureHarness() {
        std::array<uint8_t, 30> keyA{};
        std::array<uint8_t, 30> keyB{};
        for (size_t i = 0; i < 30; ++i) {
            keyA[i] = static_cast<uint8_t>(0x30 + i);
            keyB[i] = static_cast<uint8_t>(0x70 + i);
        }
        FLUX_CHECK(srtp.init(keyA, keyB) == Flux_Ok);

        sock.setWriteHook([this](char* data, int32_t nb) -> int32_t {
            if (data == nullptr || nb <= 0) {
                return ERROR_RTC_SOCKET;
            }
            ++pliPacketsSent;
            return Flux_Ok;
        });

        peerInfo.uid = 77;
        ctx.peerInfo = &peerInfo;
        ctx.peerCallback = &peerCallback;
        ctx.sock = &sock;
        ctx.srtp = &srtp;
        FluxRtcTrack vt{};
        vt.ssrc = 0x55667788u;
        ctx.videoTracks.push(vt);
    }

    ~PliCaptureHarness() {
        ctx.sock = nullptr;
        ctx.srtp = nullptr;
        ctx.peerInfo = nullptr;
        ctx.peerCallback = nullptr;
    }
};

void testH264PliThrottling() {
    // Case A: First packet is a keyframe (IDR) -> 0 PLIs sent!
    {
        PliCaptureHarness h;
        FluxPullTrackH264 track{};
        flux_create_pullTrackH264(&h.ctx, &track);

        ByteVec idr = makePatternNalu(0x65, 32, 0x10);
        FluxRtpPacket pkt{};
        pkt.header.sequence = 100;
        pkt.header.timestamp = 90000;
        pkt.header.marker = 1;
        pkt.payload = reinterpret_cast<char*>(idr.data());
        pkt.nb = static_cast<int32_t>(idr.size());

        FLUX_CHECK(flux_pulltrackH264_on_rtp(&h.ctx, &track, &pkt) == Flux_Ok);
        FLUX_CHECK(track.hasRequestKeyframe == fluxtrue);
        FLUX_CHECK(h.pliPacketsSent == 0);

        flux_destroy_pullTrackH264(&track);
    }

    // Case B: 50 P-frames in < 300ms -> only 1 PLI, 0 orphan packets cached;
    //         after > 300ms -> 2nd PLI allowed; after IDR arrives -> no more PLIs.
    {
        PliCaptureHarness h;
        FluxPullTrackH264 track{};
        flux_create_pullTrackH264(&h.ctx, &track);

        ByteVec pNalu = makePatternNalu(0x41, 24, 0x20);
        for (uint16_t i = 0; i < 50; ++i) {
            FluxRtpPacket pkt{};
            pkt.header.sequence = static_cast<uint16_t>(200 + i);
            pkt.header.timestamp = 90000 + i * 3000;
            pkt.header.marker = 1;
            pkt.payload = reinterpret_cast<char*>(pNalu.data());
            pkt.nb = static_cast<int32_t>(pNalu.size());
            FLUX_CHECK(flux_pulltrackH264_on_rtp(&h.ctx, &track, &pkt) == Flux_Ok);
        }
        FLUX_CHECK(track.hasRequestKeyframe == fluxfalse);
        FLUX_CHECK(h.pliPacketsSent == 1);

        // Verify orphan P-frames did not pollute cache_video_pkts.
        int cachedCount = 0;
        for (int i = 0; i < FLUX_RTC_RECV_BUFFER_COUNT; ++i) {
            if (track.cache_video_pkts[i].in_use) {
                ++cachedCount;
            }
        }
        FLUX_CHECK(cachedCount == 0);

        // Wait past kMinPliIntervalMs (300ms) -> next P-frame triggers 2nd PLI.
        std::this_thread::sleep_for(std::chrono::milliseconds(kMinPliIntervalMs + 25));
        {
            FluxRtpPacket pkt{};
            pkt.header.sequence = 250;
            pkt.header.timestamp = 90000 + 50 * 3000;
            pkt.header.marker = 1;
            pkt.payload = reinterpret_cast<char*>(pNalu.data());
            pkt.nb = static_cast<int32_t>(pNalu.size());
            FLUX_CHECK(flux_pulltrackH264_on_rtp(&h.ctx, &track, &pkt) == Flux_Ok);
        }
        FLUX_CHECK(h.pliPacketsSent == 2);

        // Keyframe arrives -> no extra PLI, and subsequent P-frames don't send PLI.
        ByteVec idr = makePatternNalu(0x65, 32, 0x30);
        {
            FluxRtpPacket pkt{};
            pkt.header.sequence = 251;
            pkt.header.timestamp = 90000 + 51 * 3000;
            pkt.header.marker = 1;
            pkt.payload = reinterpret_cast<char*>(idr.data());
            pkt.nb = static_cast<int32_t>(idr.size());
            FLUX_CHECK(flux_pulltrackH264_on_rtp(&h.ctx, &track, &pkt) == Flux_Ok);
        }
        FLUX_CHECK(track.hasRequestKeyframe == fluxtrue);
        FLUX_CHECK(h.pliPacketsSent == 2);

        flux_destroy_pullTrackH264(&track);
    }
}

void testH265PliThrottling() {
    // Case A: First packet is an H.265 IDR keyframe -> 0 PLIs sent!
    {
        PliCaptureHarness h;
        FluxPullTrackH265 track{};
        flux_create_pullTrackH265(&h.ctx, &track);

        ByteVec idr = makeHevcNalu(FLUX_NAL_UNIT_CODED_SLICE_IDR, 32, 0x10);
        FluxRtpPacket pkt{};
        pkt.header.sequence = 300;
        pkt.header.timestamp = 90000;
        pkt.header.marker = 1;
        pkt.payload = reinterpret_cast<char*>(idr.data());
        pkt.nb = static_cast<int32_t>(idr.size());

        FLUX_CHECK(flux_pulltrackH265_on_rtp(&h.ctx, &track, &pkt) == Flux_Ok);
        FLUX_CHECK(track.hasRequestKeyframe == fluxtrue);
        FLUX_CHECK(h.pliPacketsSent == 0);

        flux_destroy_pullTrackH265(&track);
    }

    // Case B: 50 H.265 P-frames in < 300ms -> 1 PLI, 0 cached orphans; after > 300ms -> 2nd PLI.
    {
        PliCaptureHarness h;
        FluxPullTrackH265 track{};
        flux_create_pullTrackH265(&h.ctx, &track);

        ByteVec pNalu = makeHevcNalu(FLUX_NAL_UNIT_CODED_SLICE_TRAIL_R, 24, 0x20);
        for (uint16_t i = 0; i < 50; ++i) {
            FluxRtpPacket pkt{};
            pkt.header.sequence = static_cast<uint16_t>(400 + i);
            pkt.header.timestamp = 90000 + i * 3000;
            pkt.header.marker = 1;
            pkt.payload = reinterpret_cast<char*>(pNalu.data());
            pkt.nb = static_cast<int32_t>(pNalu.size());
            FLUX_CHECK(flux_pulltrackH265_on_rtp(&h.ctx, &track, &pkt) == Flux_Ok);
        }
        FLUX_CHECK(track.hasRequestKeyframe == fluxfalse);
        FLUX_CHECK(h.pliPacketsSent == 1);

        int cachedCount = 0;
        for (int i = 0; i < FLUX_RTC_RECV_BUFFER_COUNT; ++i) {
            if (track.cache_video_pkts[i].in_use) {
                ++cachedCount;
            }
        }
        FLUX_CHECK(cachedCount == 0);

        std::this_thread::sleep_for(std::chrono::milliseconds(kMinPliIntervalMs + 25));
        {
            FluxRtpPacket pkt{};
            pkt.header.sequence = 450;
            pkt.header.timestamp = 90000 + 50 * 3000;
            pkt.header.marker = 1;
            pkt.payload = reinterpret_cast<char*>(pNalu.data());
            pkt.nb = static_cast<int32_t>(pNalu.size());
            FLUX_CHECK(flux_pulltrackH265_on_rtp(&h.ctx, &track, &pkt) == Flux_Ok);
        }
        FLUX_CHECK(h.pliPacketsSent == 2);

        flux_destroy_pullTrackH265(&track);
    }
}

} // namespace

int main() {
    testFanOutAndNackIsolation();
    testTwccMalformedAndEdgeCases();
    testH264PliThrottling();
    testH265PliThrottling();

    if (g_failures == 0) {
        std::printf("[PASS] test_rtc_regressions: all 1-to-N fan-out, NACK, TWCC, and PLI checks passed\n");
        return 0;
    }
    std::fprintf(stderr, "[FAIL] test_rtc_regressions: %d check(s) failed\n", g_failures);
    return 1;
}
