//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
// Unit tests for FluxRTC RTP & RTCP codecs, NACK window/queue, and TWCC feedback.
//
#include <internal/util/buffer/FluxBuffer.h>
#include <internal/util/fluxrtptype.h>
#include <rtp/FluxReceiveNackBuffer.h>
#include <rtp/FluxRtcp.h>
#include <rtp/FluxRtcpApp.h>
#include <rtp/FluxRtcpBye.h>
#include <rtp/FluxRtcpCommon.h>
#include <rtp/FluxRtcpCompound.h>
#include <rtp/FluxRtcpNack.h>
#include <rtp/FluxRtcpPli.h>
#include <rtp/FluxRtcpPsfbCommon.h>
#include <rtp/FluxRtcpRR.h>
#include <rtp/FluxRtcpRpsi.h>
#include <rtp/FluxRtcpSR.h>
#include <rtp/FluxRtcpSli.h>
#include <rtp/FluxRtcpTWCC.h>
#include <rtp/FluxRtcpXr.h>
#include <rtp/FluxRtp.h>
#include <rtp/FluxRtpBuffer.h>
#include <rtp/FluxRtpFUAPayload.h>
#include <rtp/FluxRtpHeader.h>
#include <rtp/FluxRtpPacket.h>
#include <rtp/FluxRtpRawPayload.h>
#include <rtp/FluxRtpRecvNack.h>
#include <rtp/FluxRtpSTAPPayload.h>

#include <array>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <thread>
#include <vector>

#define FLUX_CHECK(cond)                                                                 \
    do {                                                                                 \
        if (!(cond)) {                                                                   \
            std::cerr << "[FAIL] " << __FILE__ << ":" << __LINE__ << ": " #cond << "\n"; \
            std::abort();                                                                \
        }                                                                                \
    } while (0)

namespace {

// ---------------------------------------------------------------------------
// 1. RTP Header, Extensions (0xBEDE TWCC + AudioLevel), Fast Parsers, Seq Math
// ---------------------------------------------------------------------------
void testRtpHeaderAndExtensions() {
    using namespace fluxrtc::rtp;

    // Sequence number helpers across 16-bit wrap-around
    FLUX_CHECK(seqIsNewer(101, 100));
    FLUX_CHECK(!seqIsNewer(100, 100));
    FLUX_CHECK(!seqIsNewer(99, 100));
    FLUX_CHECK(seqIsNewer(2, 65534));
    FLUX_CHECK(seqIsRollback(2, 65534));
    FLUX_CHECK(!seqIsRollback(101, 100));
    FLUX_CHECK(seqDistance(2, 65534) == 4);
    FLUX_CHECK(seqDistance(65534, 2) == -4);

    // Encode RTP header with CSRC, TWCC + AudioLevel extensions, and padding
    FluxRtpHeader src{};
    src.payload_type = 96;
    src.marker = 1;
    src.sequence = 42001;
    src.timestamp = 0x12345678u;
    src.ssrc = 0xDEADBEEFu;
    src.cc = 2;
    src.csrc[0] = 0x11112222u;
    src.csrc[1] = 0x33334444u;
    src.padding_length = 4;

    src.extensions.has_ext = fluxtrue;
    src.extensions.twcc.has_twcc = fluxtrue;
    src.extensions.twcc.id = 5;
    src.extensions.twcc.sn = 1337;
    src.extensions.audio_level.has_ext = fluxtrue;
    src.extensions.audio_level.id = 1;
    src.extensions.audio_level.value = 0xA5;

    std::array<char, 256> raw{};
    fluxrtc::ByteBuffer enc(raw.data(), static_cast<int32_t>(raw.size()));
    FLUX_CHECK(src.encode(enc) == Flux_Ok);
    const char payloadData[] = {'A', 'B', 'C', 'D'};
    enc.writeBytes(payloadData, 4);
    // 4-byte RTP padding (last byte = padding length 4)
    enc.writeU8(0);
    enc.writeU8(0);
    enc.writeU8(0);
    enc.writeU8(4);

    const int32_t pktLen = enc.pos();

    // Fast parsers
    FLUX_CHECK(fastParseSsrc(raw.data(), pktLen) == 0xDEADBEEFu);
    FLUX_CHECK(fastParsePt(raw.data(), pktLen) == 96);
    FLUX_CHECK(fastParseSsrc(raw.data(), 8) == 0);
    FLUX_CHECK(fastParsePt(raw.data(), 8) == 0);

    uint16_t fastTwccSn = 0;
    FLUX_CHECK(fastParseTwcc(raw.data(), pktLen, 5, fastTwccSn) == Flux_Ok);
    FLUX_CHECK(fastTwccSn == 1337);
    FLUX_CHECK(fastParseTwcc(raw.data(), 10, 5, fastTwccSn) != Flux_Ok);

    // Full header decode with registered extension IDs
    FluxRtpExtensionTypes extTypes{};
    extTypes.ids[kRtpExtensionTransportSequenceNumber] = 5;
    extTypes.ids[kRtpExtensionAudioLevel] = 1;

    fluxrtc::ByteBuffer dec(raw.data(), pktLen);
    FluxRtpHeader dst{};
    dst.extensions.types = &extTypes;
    dst.extensions.decode_twcc_extension = fluxtrue;
    // Note: FluxRtpHeader::decode resets extensions before decoding; test direct extension decode too.
    FLUX_CHECK(dst.decode(dec) == Flux_Ok);
    FLUX_CHECK(dst.payload_type == 96);
    FLUX_CHECK(dst.marker == 1);
    FLUX_CHECK(dst.sequence == 42001);
    FLUX_CHECK(dst.timestamp == 0x12345678u);
    FLUX_CHECK(dst.ssrc == 0xDEADBEEFu);
    FLUX_CHECK(dst.cc == 2);
    FLUX_CHECK(dst.csrc[0] == 0x11112222u && dst.csrc[1] == 0x33334444u);
    FLUX_CHECK(dst.padding_length == 4);

    // Standalone extension encode/decode roundtrip with extension type table
    std::array<char, 64> extRaw{};
    fluxrtc::ByteBuffer extEnc(extRaw.data(), static_cast<int32_t>(extRaw.size()));
    FLUX_CHECK(encodeExtensions(src.extensions, extEnc) == Flux_Ok);

    fluxrtc::ByteBuffer extDec(extRaw.data(), extEnc.pos());
    FluxRtpExtensions parsedExt{};
    parsedExt.types = &extTypes;
    parsedExt.decode_twcc_extension = fluxtrue;
    FLUX_CHECK(decodeExtensions(parsedExt, extDec) == Flux_Ok);
    FLUX_CHECK(parsedExt.has_ext == fluxtrue);
    FLUX_CHECK(parsedExt.twcc.has_twcc == fluxtrue);
    FLUX_CHECK(parsedExt.twcc.id == 5 && parsedExt.twcc.sn == 1337);
    FLUX_CHECK(parsedExt.audio_level.has_ext == fluxtrue);
    FLUX_CHECK(parsedExt.audio_level.id == 1 && parsedExt.audio_level.value == 0xA5);

    std::cout << "[PASS] testRtpHeaderAndExtensions\n";
}

// ---------------------------------------------------------------------------
// 2. FluxRtpBuffer & FluxRtpPacket (custom unitSize, wrap, decode, padding)
// ---------------------------------------------------------------------------
void testRtpBufferAndPacket() {
    // Verify custom unitSize works cleanly without hardcoding kRtpPacketSize
    FluxRtpBuffer pool(4, 64);
    char* s1 = pool.allocate();
    char* s2 = pool.allocate();
    char* s3 = pool.allocate();
    char* s4 = pool.allocate();
    char* s5 = pool.allocate();
    FLUX_CHECK(s1 != nullptr && s2 != nullptr && s3 != nullptr && s4 != nullptr);
    FLUX_CHECK(s2 - s1 == 64);
    FLUX_CHECK(s5 == s1); // wrapped around cleanly

    // Build an RTP packet with padding and decode via FluxRtpPacket::wrap + decode
    FluxRtpHeader hdr{};
    hdr.payload_type = 111;
    hdr.sequence = 7;
    hdr.timestamp = 960;
    hdr.ssrc = 0xCAFEBABEu;
    hdr.padding_length = 3;

    std::array<char, 64> wire{};
    fluxrtc::ByteBuffer enc(wire.data(), static_cast<int32_t>(wire.size()));
    FLUX_CHECK(hdr.encode(enc) == Flux_Ok);
    const char media[] = {'O', 'P', 'U', 'S', '!'};
    enc.writeBytes(media, 5);
    enc.writeU8(0);
    enc.writeU8(0);
    enc.writeU8(3);

    FluxRtpPacket pkt{};
    char* wrapped = pkt.wrap(&pool, wire.data(), enc.pos());
    FLUX_CHECK(wrapped != nullptr);
    FLUX_CHECK(pkt.actual_buffer_size == enc.pos());

    fluxrtc::ByteBuffer dec(wrapped, enc.pos());
    FLUX_CHECK(pkt.decode(dec) == Flux_Ok);
    FLUX_CHECK(pkt.header.ssrc == 0xCAFEBABEu);
    FLUX_CHECK(pkt.header.padding_length == 3);
    FLUX_CHECK(pkt.nb == 5);
    FLUX_CHECK(std::memcmp(pkt.payload, media, 5) == 0);

    // setPadding & addPadding delta accounting
    pkt.cached_payload_size = 100;
    pkt.setPadding(8); // delta = +5
    FLUX_CHECK(pkt.header.padding_length == 8);
    FLUX_CHECK(pkt.cached_payload_size == 105);
    pkt.addPadding(4); // delta = +4
    FLUX_CHECK(pkt.header.padding_length == 12);
    FLUX_CHECK(pkt.cached_payload_size == 109);

    pkt.reset();
    FLUX_CHECK(pkt.payload == nullptr && pkt.nb == 0 && pkt.header.ssrc == 0);

    std::cout << "[PASS] testRtpBufferAndPacket\n";
}

// ---------------------------------------------------------------------------
// 3. RTP Payload Codecs: Raw, H.264/H.265 FU-A, H.264 STAP-A / H.265 AP
// ---------------------------------------------------------------------------
void testRtpPayloadCodecs() {
    // Raw payload
    {
        char payload[] = {1, 2, 3, 4, 5, 6};
        FluxRtpRawData in{};
        in.payload = payload;
        in.nb = sizeof(payload);

        std::array<char, 32> buf{};
        fluxrtc::ByteBuffer enc(buf.data(), static_cast<int32_t>(buf.size()));
        FLUX_CHECK(in.encode(enc) == Flux_Ok);

        fluxrtc::ByteBuffer dec(buf.data(), enc.pos());
        FluxRtpRawData out{};
        FLUX_CHECK(out.decode(dec) == Flux_Ok);
        FLUX_CHECK(out.nb == 6 && std::memcmp(out.payload, payload, 6) == 0);
    }

    // H.264 FU-A
    {
        char slice[] = {0x11, 0x22, 0x33, 0x44};
        FluxFuaH264Data in{};
        in.start = 1;
        in.end = 0;
        in.nri = static_cast<FluxAvcNaluType>(0x60);
        in.nalu_type = FluxAvcNaluTypeIDR;
        in.payload = slice;
        in.nb = sizeof(slice);

        std::array<char, 32> buf{};
        fluxrtc::ByteBuffer enc(buf.data(), static_cast<int32_t>(buf.size()));
        FLUX_CHECK(in.encode(enc) == Flux_Ok);
        FLUX_CHECK(enc.pos() == 6);

        fluxrtc::ByteBuffer dec(buf.data(), enc.pos());
        FuaH264DataCache out{};
        FLUX_CHECK(out.decode(dec) == Flux_Ok);
        FLUX_CHECK(out.start != 0 && out.end == 0);
        FLUX_CHECK(static_cast<uint8_t>(out.nri) == 0x60);
        FLUX_CHECK(out.nalu_type == FluxAvcNaluTypeIDR);
        FLUX_CHECK(dec.left() == 4 && std::memcmp(dec.head(), slice, 4) == 0);
    }

    // H.265 FU-A (preserving header1 TID)
    {
        char slice[] = {0x55, 0x66, 0x77};
        FluxFuaH265Data in{};
        in.start = 0;
        in.end = 1;
        in.nri = static_cast<FluxHevcNaluType>(0);
        in.header1 = 0x03;
        in.nalu_type = FLUX_NAL_UNIT_CODED_SLICE_CRA;
        in.payload = slice;
        in.nb = sizeof(slice);

        std::array<char, 32> buf{};
        fluxrtc::ByteBuffer enc(buf.data(), static_cast<int32_t>(buf.size()));
        FLUX_CHECK(in.encode(enc) == Flux_Ok);
        FLUX_CHECK(enc.pos() == 6);

        fluxrtc::ByteBuffer dec(buf.data(), enc.pos());
        FuaH265DataCache out{};
        FLUX_CHECK(out.decode(dec) == Flux_Ok);
        FLUX_CHECK(out.start == 0 && out.end != 0);
        FLUX_CHECK(out.header1 == 0x03);
        FLUX_CHECK(out.nalu_type == FLUX_NAL_UNIT_CODED_SLICE_CRA);
        FLUX_CHECK(dec.left() == 3 && std::memcmp(dec.head(), slice, 3) == 0);
    }

    // H.264 STAP-A
    {
        char spsBytes[] = {0x67, 0x42, static_cast<char>(0xE0), 0x1F};
        char ppsBytes[] = {0x68, static_cast<char>(0xCE), 0x38};
        FluxRtpSTAPData in;
        in.init();
        in.nri = 0x60;
        in.nalus.push(FluxSample{static_cast<int32_t>(sizeof(spsBytes)), spsBytes});
        in.nalus.push(FluxSample{static_cast<int32_t>(sizeof(ppsBytes)), ppsBytes});

        std::array<char, 64> buf{};
        fluxrtc::ByteBuffer enc(buf.data(), static_cast<int32_t>(buf.size()));
        FLUX_CHECK(in.encodeH264(enc) == Flux_Ok);

        FluxRtpSTAPData out;
        out.init();
        fluxrtc::ByteBuffer dec(buf.data(), enc.pos());
        FLUX_CHECK(out.decodeH264(dec) == Flux_Ok);
        FLUX_CHECK(out.nalus.size() == 2);
        FluxSample* sps = out.getH264Sps();
        FluxSample* pps = out.getH264Pps();
        FLUX_CHECK(sps != nullptr && sps->nb == 4 && std::memcmp(sps->bytes, spsBytes, 4) == 0);
        FLUX_CHECK(pps != nullptr && pps->nb == 3 && std::memcmp(pps->bytes, ppsBytes, 3) == 0);
    }

    // H.265 AP (VPS + SPS + PPS)
    {
        char vpsBytes[] = {static_cast<char>(FLUX_NAL_UNIT_VPS << 1), 0x01, 0x0A};
        char spsBytes[] = {static_cast<char>(FLUX_NAL_UNIT_SPS << 1), 0x01, 0x0B, 0x0C};
        char ppsBytes[] = {static_cast<char>(FLUX_NAL_UNIT_PPS << 1), 0x01, 0x0D};

        FluxRtpSTAPData in;
        in.init();
        in.nalus.push(FluxSample{static_cast<int32_t>(sizeof(vpsBytes)), vpsBytes});
        in.nalus.push(FluxSample{static_cast<int32_t>(sizeof(spsBytes)), spsBytes});
        in.nalus.push(FluxSample{static_cast<int32_t>(sizeof(ppsBytes)), ppsBytes});

        std::array<char, 64> buf{};
        fluxrtc::ByteBuffer enc(buf.data(), static_cast<int32_t>(buf.size()));
        FLUX_CHECK(in.encodeH265(enc) == Flux_Ok);

        FluxRtpSTAPData out;
        out.init();
        fluxrtc::ByteBuffer dec(buf.data(), enc.pos());
        FLUX_CHECK(out.decodeH265(dec) == Flux_Ok);
        FLUX_CHECK(out.nalus.size() == 3);
        FLUX_CHECK(out.getH265Vps() != nullptr && out.getH265Vps()->nb == 3);
        FLUX_CHECK(out.getH265Sps() != nullptr && out.getH265Sps()->nb == 4);
        FLUX_CHECK(out.getH265Pps() != nullptr && out.getH265Pps()->nb == 3);
    }

    std::cout << "[PASS] testRtpPayloadCodecs\n";
}

// ---------------------------------------------------------------------------
// 4. FluxReceiveNackBuffer & FluxRtpRecvNack (gap detection, wrap-around, expiry)
// ---------------------------------------------------------------------------
void testNackBufferAndQueue() {
    FluxReceiveNackBuffer nackBuf(128);
    FLUX_CHECK(nackBuf.empty());

    uint16_t first = 0, last = 0;
    FLUX_CHECK(nackBuf.update(65534, first, last) == Flux_Ok);
    FLUX_CHECK(nackBuf.begin == 65534 && nackBuf.end == 65535);
    FLUX_CHECK(nackBuf.extendedHighestSequence() == 65534u);

    // Jump across wrap-around: 65534 -> 2 (missing 65535, 0, 1)
    FLUX_CHECK(nackBuf.update(2, first, last) == Flux_Ok);
    FLUX_CHECK(first == 65535 && last == 2);
    FLUX_CHECK(nackBuf.seqFlipBacks == 1);
    FLUX_CHECK(nackBuf.extendedHighestSequence() == 65536u + 2u);

    nackBuf.set(2, 2);
    FLUX_CHECK(nackBuf.at(2) == 2);
    nackBuf.notifyDropSeq(2);
    FLUX_CHECK(nackBuf.at(2) == -1);
    FLUX_CHECK(nackBuf.begin == 3);

    // FluxRtpRecvNack sorted wrap-around insertion, dedup, find, remove, RTT, collectNackSeqs
    FluxRtpRecvNack recvNack(&nackBuf, 10);
    recvNack.initRtcpNack(0x11223344u);
    FLUX_CHECK(recvNack.isEmpty());

    recvNack.insert(65535, 3); // inserts 65535, 0, 1, 2
    recvNack.insert(65535, 2); // duplicates must be ignored
    FLUX_CHECK(recvNack.queue.size() == 4);
    FLUX_CHECK(recvNack.queue[0].sn == 65535);
    FLUX_CHECK(recvNack.queue[1].sn == 0);
    FLUX_CHECK(recvNack.queue[2].sn == 1);
    FLUX_CHECK(recvNack.queue[3].sn == 2);

    FLUX_CHECK(recvNack.find(1) != nullptr && recvNack.find(1)->sn == 1);
    recvNack.remove(1);
    FLUX_CHECK(recvNack.find(1) == nullptr);
    FLUX_CHECK(recvNack.queue.size() == 3);

    // Force immediate NACK collection + test expiry without skipping adjacent elements
    recvNack.opts.nackCheckInterval = 0;
    recvNack.opts.firstNackInterval = 0;
    recvNack.opts.minNackInterval = 0;
    recvNack.opts.nackInterval = 0;
    recvNack.opts.maxReqCount = 1;
    // Mark first two entries as exceeded maxReqCount so both should be erased in one pass
    recvNack.queue[0].reqNackCount = 5;
    recvNack.queue[1].reqNackCount = 5;

    uint32_t timeouts = 0;
    recvNack.rtcp.nack->clear();
    recvNack.collectNackSeqs(recvNack.rtcp.nack, timeouts);
    FLUX_CHECK(timeouts == 2);
    FLUX_CHECK(recvNack.queue.size() == 1);
    FLUX_CHECK(recvNack.queue[0].sn == 2);
    FLUX_CHECK(recvNack.rtcp.nack->vsize == 1 && recvNack.rtcp.nack->nacks[0] == 2);

    // RTT smoothing & clamping
    recvNack.updateRtt(2000);
    FLUX_CHECK(recvNack.opts.nackInterval <= recvNack.opts.maxNackInterval);

    // Overflow reset
    recvNack.insert(10, 25);
    recvNack.checkQueueSize();
    FLUX_CHECK(recvNack.isEmpty());
    FLUX_CHECK(!nackBuf.initialized);

    std::cout << "[PASS] testNackBufferAndQueue\n";
}

// ---------------------------------------------------------------------------
// 5. RTCP Packets & Compound Roundtrip (SR, RR, Empty RR, NACK, PLI, APP, BYE, XR, TWCC)
// ---------------------------------------------------------------------------
void testRtcpCodecsAndCompound() {
    using namespace fluxrtc::rtcp;

    // 5.1 APP packet (4-byte ASCII name + 4-byte aligned payload + isApp check)
    {
        FluxRtcpCommon app;
        initApp(app);
        app.ssrc = 0x01020304u;
        std::memcpy(app.appName, "FLUX", 4);
        const uint8_t payload[] = {10, 20, 30, 40, 50};
        FLUX_CHECK(setAppPayload(app, payload, 5) == Flux_Ok);
        FLUX_CHECK(app.payloadLen == 8); // padded to 4-byte boundary

        std::array<char, 128> raw{};
        fluxrtc::ByteBuffer enc(raw.data(), static_cast<int32_t>(raw.size()));
        FLUX_CHECK(encodeApp(app, enc) == Flux_Ok);
        FLUX_CHECK(isApp(reinterpret_cast<const uint8_t*>(raw.data()), enc.pos()));

        FluxRtcpCommon decoded;
        fluxrtc::ByteBuffer dec(raw.data(), enc.pos());
        FLUX_CHECK(decodeApp(decoded, dec) == Flux_Ok);
        FLUX_CHECK(decoded.ssrc == 0x01020304u);
        FLUX_CHECK(decoded.appName != nullptr && std::memcmp(decoded.appName, "FLUX", 4) == 0);
        FLUX_CHECK(decoded.payloadLen == 8);
        FLUX_CHECK(std::memcmp(decoded.payload, payload, 5) == 0);
    }

    // 5.2 BYE packet
    {
        FluxRtcpCommon bye;
        initBye(bye);
        bye.ssrc = 0x55667788u;
        bye.header.rc = 1;
        bye.header.length = 1;

        std::array<char, 64> raw{};
        fluxrtc::ByteBuffer enc(raw.data(), static_cast<int32_t>(raw.size()));
        FLUX_CHECK(encodeBye(bye, enc) == Flux_Ok);

        FluxRtcpCommon decoded;
        fluxrtc::ByteBuffer dec(raw.data(), enc.pos());
        FLUX_CHECK(decodeBye(decoded, dec) == Flux_Ok);
        FLUX_CHECK(decoded.header.type == FluxRtcpType_bye && decoded.ssrc == 0x55667788u);
    }

    // 5.3 Multi-packet RTCP Compound: Empty RR (rc=0) + SR + RR + NACK + PLI + TWCC
    std::array<char, 4096> compoundRaw{};
    fluxrtc::ByteBuffer enc(compoundRaw.data(), static_cast<int32_t>(compoundRaw.size()));

    // (a) Empty RR (RC=0, length=1 -> 8 bytes total)
    {
        FluxRtcpHeader emptyRrHdr{};
        emptyRrHdr.version = kRtcpVersion;
        emptyRrHdr.type = FluxRtcpType_rr;
        emptyRrHdr.rc = 0;
        emptyRrHdr.length = 1;
        FLUX_CHECK(encodeHeader(emptyRrHdr, 0x00000001u, enc) == Flux_Ok);
    }

    // (b) SR
    {
        FluxRtcpCommon sr;
        initSR(sr);
        sr.ssrc = 0x11111111u;
        sr.sr->ntp = 0x0123456789ABCDEFULL;
        sr.sr->rtp_ts = 90000u;
        sr.sr->send_rtp_packets = 150u;
        sr.sr->send_rtp_bytes = 180000u;
        FLUX_CHECK(encodeSR(sr, enc) == Flux_Ok);
    }

    // (c) RR
    {
        FluxRtcpCommon rr;
        initRR(rr);
        rr.ssrc = 0x22222222u;
        rr.rb->ssrc = 0x11111111u;
        rr.rb->fraction_lost = 12;
        rr.rb->lost_packets = 345;
        rr.rb->highest_sn = 65540;
        rr.rb->jitter = 42;
        setRRSenderNtp(rr, 0x0123456789ABCDEFULL);
        rr.rb->dlsr = 1000;
        FLUX_CHECK(encodeRR(rr, enc) == Flux_Ok);
    }

    // (d) NACK spanning multiple PID/BLP chunks (100, 101, 105, 130, 132)
    {
        FluxRtcpCommon nack;
        initNack(nack, 0x33333333u);
        nack.nack->mediaSsrc = 0x44444444u;
        nack.nack->addSn(100);
        nack.nack->addSn(101);
        nack.nack->addSn(105);
        nack.nack->addSn(130);
        nack.nack->addSn(132);
        FLUX_CHECK(encodeNack(nack, enc) == Flux_Ok);
    }

    // (e) PLI
    {
        FluxRtcpCommon pli;
        initPli(pli);
        pli.ssrc = 0x55555555u;
        pli.mediaSsrc = 0x66666666u;
        FLUX_CHECK(encodePli(pli, enc) == Flux_Ok);
    }

    // (f) TWCC Feedback
    {
        FluxRecvTWCC twcc;
        twcc.ssrc = 0x77777777u;
        twcc.mediaSsrc = 0x88888888u;
        twcc.fb_pkt_count = 3;
        const uint16_t seqs[] = {10, 11, 13, 14}; // seq 12 lost
        const int64_t timesUs[] = {1000000, 1005000, 1020000, 1090000}; // small + large delta
        for (int i = 0; i < 4; ++i) {
            twcc.tss[FLUX_GET_RECV_BUFFER_INDEX(seqs[i])] = timesUs[i];
            twcc.sns.insert(seqs[i]);
        }
        FLUX_CHECK(twcc.encode(enc) == Flux_Ok);
    }

    // Decode the entire compound RTCP buffer in one pass
    FluxRtcpCompound compound;
    compound.init();
    fluxrtc::ByteBuffer dec(compoundRaw.data(), enc.pos());
    FLUX_CHECK(compound.decode(dec) == Flux_Ok);

    // Empty RR was skipped cleanly (no leak), leaving 5 decoded RTCP packets
    FLUX_CHECK(compound.rtcpVector.size() == 5);

    // Verify SR
    const FluxRtcpCommon& dSr = compound.rtcpVector[0];
    FLUX_CHECK(dSr.header.type == FluxRtcpType_sr);
    FLUX_CHECK(dSr.ssrc == 0x11111111u);
    FLUX_CHECK(dSr.sr != nullptr);
    FLUX_CHECK(dSr.sr->ntp == 0x0123456789ABCDEFULL);
    FLUX_CHECK(dSr.sr->rtp_ts == 90000u && dSr.sr->send_rtp_packets == 150u && dSr.sr->send_rtp_bytes == 180000u);

    // Verify RR
    const FluxRtcpCommon& dRr = compound.rtcpVector[1];
    FLUX_CHECK(dRr.header.type == FluxRtcpType_rr);
    FLUX_CHECK(dRr.rb != nullptr);
    FLUX_CHECK(dRr.rb->ssrc == 0x11111111u && dRr.rb->fraction_lost == 12 && dRr.rb->lost_packets == 345);
    FLUX_CHECK(dRr.rb->lsr == 0x456789ABu);

    // Verify NACK (all 5 sequence numbers across 2 PID/BLP chunks preserved accurately)
    const FluxRtcpCommon& dNack = compound.rtcpVector[2];
    FLUX_CHECK(dNack.header.type == FluxRtcpType_rtpfb && dNack.header.rc == 1);
    FLUX_CHECK(dNack.nack != nullptr && dNack.nack->mediaSsrc == 0x44444444u);
    FLUX_CHECK(dNack.nack->vsize == 5);
    FLUX_CHECK(dNack.nack->nacks[0] == 100 && dNack.nack->nacks[1] == 101 &&
               dNack.nack->nacks[2] == 105 && dNack.nack->nacks[3] == 130 &&
               dNack.nack->nacks[4] == 132);

    // Verify PLI
    const FluxRtcpCommon& dPli = compound.rtcpVector[3];
    FLUX_CHECK(dPli.header.type == FluxRtcpType_psfb && dPli.header.rc == kPLI);
    FLUX_CHECK(dPli.ssrc == 0x55555555u && dPli.mediaSsrc == 0x66666666u);

    // Verify TWCC
    const FluxRtcpCommon& dTwcc = compound.rtcpVector[4];
    FLUX_CHECK(dTwcc.header.type == FluxRtcpType_rtpfb && dTwcc.header.rc == 15);
    FLUX_CHECK(dTwcc.ssrc == 0x77777777u && dTwcc.payloadLen > 0);

    compound.clear();
    FLUX_CHECK(compound.rtcpVector.empty());

    std::cout << "[PASS] testRtcpCodecsAndCompound\n";
}

} // namespace

int main() {
    testRtpHeaderAndExtensions();
    testRtpBufferAndPacket();
    testRtpPayloadCodecs();
    testNackBufferAndQueue();
    testRtcpCodecsAndCompound();
    std::cout << "ALL RTP/RTCP TESTS PASSED\n";
    return 0;
}
