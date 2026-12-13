//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
// Unit tests for the modern C++20 FluxRTC public SDK API (<fluxrtc/fluxrtc.hpp>):
//   - AnnexBScanner range-based iteration, extractParameterSets, normalizeAnnexB4
//   - PeerConnection lifecycle, SDP/ICE signaling, sendVideo/sendAudio/sendText,
//     callback dispatch (onVideo, onKeyframeRequest, onConnectionStateChange),
//     and WhipClient signaling integration.
//
#include <fluxrtc/fluxrtc.hpp>
#include <internal/audio/FluxAudioMix.h>
#include <internal/audio/FluxAudioUtil.h>
#include <internal/util/buffer/FluxByteRingBuffer.h>
#include <internal/util/buffer/FluxEncodedVideoBuffer.h>
#include <internal/util/buffer/FluxFrameRingBuffer.h>
#include <internal/util/sys/FluxEndian.h>
#include <internal/util/sys/FluxFile.h>
#include <internal/util/sys/FluxMath.h>
#include <internal/util/sys/FluxSsrc.h>
#include <internal/util/sys/FluxString.h>

// Native hooks mocked below to exercise PeerConnection.cpp & WhipClient.cpp end-to-end
#include <internal/rtc/FluxPeerConnection.h>
#include <internal/rtc/FluxWhip.h>
#include <push/FluxPushDataSession.h>

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <string>
#include <vector>

#define FLUX_CHECK(cond)                                                                 \
    do {                                                                                 \
        if (!(cond)) {                                                                   \
            std::cerr << "[FAIL] " << __FILE__ << ":" << __LINE__ << ": " #cond << "\n"; \
            std::abort();                                                                \
        }                                                                                \
    } while (0)

namespace {

struct MockCoreState {
    int videoTracksAdded{0};
    int audioTracksAdded{0};
    int transceiversAdded{0};
    int dataChannelsCreated{0};
    int videoPushCalls{0};
    int totalVideoRtpPkts{0};
    int audioPushCalls{0};
    int messagePushCalls{0};
    int pliRequested{0};
    int closeCalls{0};
    std::string lastLocalSdp;
    std::string lastRemoteSdp;
    std::string lastCandidate;
    std::string lastWhipUrl;
    int32_t lastSfuServer{-1};
    FluxVideoCodec lastVideoCodec{Flux_VED_H264};
    bool connected{true};
};

MockCoreState g_mock;

int32_t mockAddAudio(FluxPeer*, FluxAudioCodec) {
    ++g_mock.audioTracksAdded;
    return Flux_Ok;
}
int32_t mockAddVideo(FluxPeer*, FluxVideoCodec codec) {
    ++g_mock.videoTracksAdded;
    g_mock.lastVideoCodec = codec;
    return Flux_Ok;
}
int32_t mockAddTransceiver(FluxPeer*, FluxMediaTrack, FluxRtcDirection) {
    ++g_mock.transceiversAdded;
    return Flux_Ok;
}
int32_t mockCreateDataChannel(FluxPeer*) {
    ++g_mock.dataChannelsCreated;
    return Flux_Ok;
}
int32_t mockCreateOffer(FluxPeer*, char** psdp) {
    const char* offer = "v=0\r\no=- 1 1 IN IP4 127.0.0.1\r\ns=FluxRTC\r\n";
    *psdp = static_cast<char*>(std::calloc(1, std::strlen(offer) + 1));
    std::strcpy(*psdp, offer);
    return Flux_Ok;
}
int32_t mockCreateAnswer(FluxPeer*, char* answer) {
    std::strcpy(answer, "v=0\r\ns=FluxRTCAnswer\r\n");
    return Flux_Ok;
}
int32_t mockSetLocal(FluxPeer*, char* sdp) {
    g_mock.lastLocalSdp = sdp ? sdp : "";
    return Flux_Ok;
}
int32_t mockSetRemote(FluxPeer*, char* sdp) {
    g_mock.lastRemoteSdp = sdp ? sdp : "";
    return Flux_Ok;
}
int32_t mockAddCandidate(FluxPeer*, char* cand) {
    g_mock.lastCandidate = cand ? cand : "";
    return Flux_Ok;
}
int32_t mockClose(FluxPeer*) {
    ++g_mock.closeCalls;
    g_mock.connected = false;
    return Flux_Ok;
}
fluxbool mockIsAlive(FluxPeer*) { return g_mock.connected ? fluxtrue : fluxfalse; }
fluxbool mockIsConnected(FluxPeer*) { return g_mock.connected ? fluxtrue : fluxfalse; }
FluxRtcConnectionState mockConnState(FluxPeer*) {
    return g_mock.connected ? Flux_Conn_State_Connected : Flux_Conn_State_Closed;
}
FluxIceCandidateType mockIceType(FluxPeer*) { return FluxIceHost; }
int32_t mockOnVideo(FluxPeer*, const std::shared_ptr<const fluxrtc::detail::PacketBatch>& batch) {
    ++g_mock.videoPushCalls;
    if (batch) {
        g_mock.totalVideoRtpPkts += static_cast<int>(batch->slices.size());
    }
    return Flux_Ok;
}
int32_t mockOnAudio(FluxPeer*, const std::shared_ptr<const fluxrtc::detail::PacketBatch>& /*batch*/) {
    ++g_mock.audioPushCalls;
    return Flux_Ok;
}
int32_t mockOnMessage(FluxPeer*, FluxFrame*) {
    ++g_mock.messagePushCalls;
    return Flux_Ok;
}
int32_t mockSendPli(FluxPeer*) {
    ++g_mock.pliRequested;
    return Flux_Ok;
}

} // namespace

// Mock FluxPeerConnection methods for standalone SDK API tests (no fluxrtc_core linked)
FluxPeerConnection::~FluxPeerConnection() {
    close();
}

void FluxPeerConnection::initPeer(FluxPeer* p) {
    if (p) {
        p->conn = &g_mock;
    }
}

void FluxPeerConnection::init() {
    initPeer(&peer);
}

int32_t FluxPeerConnection::addAudioTrack(FluxAudioCodec codec) { return mockAddAudio(&peer, codec); }
int32_t FluxPeerConnection::addVideoTrack(FluxVideoCodec codec) { return mockAddVideo(&peer, codec); }
int32_t FluxPeerConnection::addTransceiver(FluxMediaTrack media, FluxRtcDirection dir) { return mockAddTransceiver(&peer, media, dir); }
int32_t FluxPeerConnection::createDataChannel() { return mockCreateDataChannel(&peer); }
int32_t FluxPeerConnection::createOffer(FluxPeer* p, char** psdp) { return mockCreateOffer(p, psdp); }
int32_t FluxPeerConnection::createOffer(char** psdp) { return mockCreateOffer(&peer, psdp); }
int32_t FluxPeerConnection::createAnswer(char* answer) { return mockCreateAnswer(&peer, answer); }
int32_t FluxPeerConnection::setLocalDescription(FluxPeer* p, char* sdp) { return mockSetLocal(p, sdp); }
int32_t FluxPeerConnection::setLocalDescription(char* sdp) { return mockSetLocal(&peer, sdp); }
int32_t FluxPeerConnection::setRemoteDescription(FluxPeer* p, char* sdp) { return mockSetRemote(p, sdp); }
int32_t FluxPeerConnection::setRemoteDescription(char* sdp) { return mockSetRemote(&peer, sdp); }
int32_t FluxPeerConnection::addIceCandidate(char* cand) { return mockAddCandidate(&peer, cand); }

int32_t FluxPeerConnection::close() {
    if (peer.conn) {
        mockClose(&peer);
        peer.conn = nullptr;
    }
    return Flux_Ok;
}

fluxbool FluxPeerConnection::isAlive() const { return mockIsAlive(const_cast<FluxPeer*>(&peer)); }
fluxbool FluxPeerConnection::isConnected(const FluxPeer* p) { return mockIsConnected(const_cast<FluxPeer*>(p)); }
fluxbool FluxPeerConnection::isConnected() const { return isConnected(&peer); }
FluxRtcConnectionState FluxPeerConnection::connectionState() const { return mockConnState(const_cast<FluxPeer*>(&peer)); }
FluxIceCandidateType FluxPeerConnection::iceCandidateType() const { return mockIceType(const_cast<FluxPeer*>(&peer)); }
int32_t FluxPeerConnection::onVideo(const std::shared_ptr<const fluxrtc::detail::PacketBatch>& data) { return mockOnVideo(&peer, data); }
int32_t FluxPeerConnection::onAudio(const std::shared_ptr<const fluxrtc::detail::PacketBatch>& data) { return mockOnAudio(&peer, data); }
int32_t FluxPeerConnection::onMessage(FluxFrame* frame) { return mockOnMessage(&peer, frame); }
int32_t FluxPeerConnection::sendRtcMessage(FluxRtcMessageType) { return Flux_Ok; }
int32_t FluxPeerConnection::sendRequestPli() { return mockSendPli(&peer); }

namespace fluxrtc::whip {

int32_t connectWhipWhep(FluxPeer* /*peer*/, std::string_view url) {
    g_mock.lastWhipUrl = std::string(url);
    g_mock.lastSfuServer = Flux_Server_Whip_Whep;
    return Flux_Ok;
}

int32_t connectSfu(FluxPeer* /*peer*/, std::string_view url, int32_t mediaServer) {
    g_mock.lastWhipUrl = std::string(url);
    g_mock.lastSfuServer = mediaServer;
    return Flux_Ok;
}

} // namespace fluxrtc::whip

namespace {

void testAnnexBHelpers() {
    // Mixed 3-byte & 4-byte H.264 Annex-B
    const std::vector<uint8_t> stream = {
        0x00, 0x00, 0x01, 0x67, 0x42, 0xE0, 0x1F,       // SPS (3-byte)
        0x00, 0x00, 0x00, 0x01, 0x68, 0xCE, 0x38, 0x80, // PPS (4-byte)
        0x00, 0x00, 0x01, 0x06, 0x05, 0x04, 0xAA, 0xBB, // SEI (3-byte)
        0x00, 0x00, 0x01, 0x65, 0x88, 0x84, 0x21        // IDR (3-byte)
    };

    // Range-based for loop
    int count = 0;
    int keyCount = 0;
    int seiCount = 0;
    for (const auto& nalu : fluxrtc::AnnexBScanner(stream)) {
        ++count;
        if (nalu.isKeyframe(fluxrtc::VideoCodec::H264)) ++keyCount;
        if (nalu.isSei(fluxrtc::VideoCodec::H264)) ++seiCount;
    }
    FLUX_CHECK(count == 4);
    FLUX_CHECK(keyCount == 1);
    FLUX_CHECK(seiCount == 1);

    auto ps = fluxrtc::extractParameterSets(fluxrtc::VideoCodec::H264, stream);
    FLUX_CHECK(ps.ready(fluxrtc::VideoCodec::H264));
    FLUX_CHECK(ps.sps.size() == 4 && ps.sps[0] == 0x67);
    FLUX_CHECK(ps.pps.size() == 4 && ps.pps[0] == 0x68);

    auto norm = fluxrtc::normalizeAnnexB4(stream);
    FLUX_CHECK(norm.size() == stream.size() + 3); // three 3-byte start codes expanded to 4-byte
    for (const auto& nalu : fluxrtc::AnnexBScanner(norm)) {
        FLUX_CHECK(nalu.startCodeLen == 4);
    }

    std::cout << "[PASS] testAnnexBHelpers\n";
}

void testPeerConnectionAndSignaling() {
    g_mock = MockCoreState{};

    bool gotVideoCb = false;
    bool gotKeyframeReq = false;
    bool gotConnState = false;
    bool gotDataCb = false;

    fluxrtc::PeerConfig cfg;
    cfg.uid = 7;
    cfg.direction = fluxrtc::Direction::SendRecv;
    cfg.enableAudio = true;
    cfg.enableVideo = true;
    cfg.enableDataChannel = true;
    cfg.video.codec = fluxrtc::VideoCodec::H265;
    cfg.video.width = 1920;
    cfg.video.height = 1080;
    cfg.video.fps = 60;
    cfg.iceServer.host = "1.2.3.4";
    cfg.iceServer.port = 3478;

    fluxrtc::PeerCallbacks cbs;
    cbs.onVideo = [&](const fluxrtc::VideoFrameView& v) {
        gotVideoCb = (v.isKeyframe && v.codec == fluxrtc::VideoCodec::H265 && v.data.size() == 6);
    };
    cbs.onKeyframeRequest = [&](uint32_t ssrc) {
        gotKeyframeReq = (ssrc == 12345u);
    };
    cbs.onConnectionStateChange = [&](fluxrtc::ConnectionState st) {
        gotConnState = (st == fluxrtc::ConnectionState::Connected);
    };
    cbs.onDataMessage = [&](const fluxrtc::DataMessageView& msg) {
        gotDataCb = (msg.type == fluxrtc::DataChannelType::String && msg.asText() == "hello");
    };

    {
        fluxrtc::PeerConnection pc(cfg, std::move(cbs));
        FLUX_CHECK(g_mock.videoTracksAdded == 1);
        FLUX_CHECK(g_mock.audioTracksAdded == 1);
        FLUX_CHECK(g_mock.transceiversAdded == 2);
        FLUX_CHECK(g_mock.dataChannelsCreated == 1);
        FLUX_CHECK(g_mock.lastVideoCodec == Flux_VED_H265);
        FLUX_CHECK(pc.isConnected());
        FLUX_CHECK(pc.connectionState() == fluxrtc::ConnectionState::Connected);

        // Offer / Answer / SDP / ICE
        auto offer = pc.createOffer();
        FLUX_CHECK(offer.ok());
        FLUX_CHECK(offer->find("FluxRTC") != std::string::npos);
        FLUX_CHECK(pc.setLocalDescription(*offer).ok());
        FLUX_CHECK(g_mock.lastLocalSdp == *offer);

        auto answer = pc.createAnswer();
        FLUX_CHECK(answer.ok());
        FLUX_CHECK(pc.setRemoteDescription(*answer).ok());
        // Core parser receives LF-only SDP (CRLF normalized by the SDK).
        FLUX_CHECK(g_mock.lastRemoteSdp == "v=0\ns=FluxRTCAnswer\n");
        // JSON-escaped SDP ("\\r\\n" literals) is accepted as well.
        FLUX_CHECK(pc.setRemoteDescription("v=0\\r\\ns=Escaped\\r\\n").ok());
        FLUX_CHECK(g_mock.lastRemoteSdp == "v=0\ns=Escaped\n");
        FLUX_CHECK(pc.addIceCandidate("candidate:1 1 UDP 123 127.0.0.1 9000 typ host").ok());

        // Signaling helpers (WHIP + SRS + ZLM)
        FLUX_CHECK(fluxrtc::connectSignaling(pc, "http://127.0.0.1:1985/rtc/v1/whip/?app=live&stream=s1").ok());
        FLUX_CHECK(g_mock.lastSfuServer == Flux_Server_Whip_Whep);
        FLUX_CHECK(fluxrtc::connectSignaling(pc, "webrtc://127.0.0.1/live/s1", fluxrtc::SignalingServer::Srs).ok());
        FLUX_CHECK(g_mock.lastSfuServer == Flux_Server_Srs);
        FLUX_CHECK(fluxrtc::connectSignaling(pc, "http://127.0.0.1/index/api/webrtc", fluxrtc::SignalingServer::ZlMediaKit).ok());
        FLUX_CHECK(g_mock.lastSfuServer == Flux_Server_Zlm);

        // Push H.265 standalone config + IDR directly via PeerConnection::sendVideo
        const std::vector<uint8_t> cfgH265 = {
            0x00, 0x00, 0x01, 0x40, 0x01, 0xAA, 0xBB, // VPS (32)
            0x00, 0x00, 0x01, 0x42, 0x01, 0xCC, 0xDD, // SPS (33)
            0x00, 0x00, 0x01, 0x44, 0x01, 0xEE, 0xFF, // PPS (34)
        };
        FLUX_CHECK(pc.sendVideo(cfgH265, 0).ok());
        FLUX_CHECK(g_mock.totalVideoRtpPkts == 0); // config-only: 0 RTP packets

        const std::vector<uint8_t> idrH265 = {
            0x00, 0x00, 0x00, 0x01, 0x26, 0x01, 0x11, 0x22, 0x33, 0x44 // IDR (19)
        };
        FLUX_CHECK(pc.sendVideo(idrH265, 33000).ok());
        FLUX_CHECK(g_mock.totalVideoRtpPkts == 2); // AP(VPS+SPS+PPS) + IDR

        // Push audio & DataChannel text
        const std::vector<uint8_t> opus = {0xF8, 0x01, 0x02, 0x03};
        FLUX_CHECK(pc.sendAudio(opus, 20000).ok());
        FLUX_CHECK(g_mock.audioPushCalls == 1);
        FLUX_CHECK(pc.sendText("ping").ok());
        FLUX_CHECK(g_mock.messagePushCalls == 1);
        FLUX_CHECK(pc.requestKeyframe().ok());
        FLUX_CHECK(g_mock.pliRequested == 1);

        // Simulate native callbacks arriving from core
        auto* nativePeer = static_cast<FluxPeer*>(pc.nativePeerHandle());
        FLUX_CHECK(nativePeer != nullptr);
        uint8_t fakeAnnexB[6] = {0x00, 0x00, 0x00, 0x01, 0x26, 0x01};
        FluxFrame vf{};
        vf.payload = fakeAnnexB;
        vf.nb = 6;
        vf.frametype = FLUX_Frametype_I;
        vf.mediaType = Flux_VED_H265;
        vf.pts = 90000;
        nativePeer->peerCallback.recvCallback.receiveVideo(&vf);
        nativePeer->peerCallback.rtcCallback.sendRequest(7, 12345u, Flux_Req_Sendkeyframe);
        nativePeer->peerCallback.iceCallback.onConnectionStateChange(7, Flux_Conn_State_Connected);

        const char msgTxt[] = "hello";
        FluxFrame mf{};
        mf.payload = reinterpret_cast<uint8_t*>(const_cast<char*>(msgTxt));
        mf.nb = 5;
        mf.mediaType = FLUX_DATA_CHANNEL_STRING;
        nativePeer->peerCallback.recvCallback.receiveMsg(&mf);

        FLUX_CHECK(gotVideoCb);
        FLUX_CHECK(gotKeyframeReq);
        FLUX_CHECK(gotConnState);
        FLUX_CHECK(gotDataCb);

        // Close idempotency & post-close guard
        FLUX_CHECK(pc.close().ok());
        FLUX_CHECK(!pc.isConnected());
        FLUX_CHECK(pc.connectionState() == fluxrtc::ConnectionState::Closed);
        FLUX_CHECK(!pc.sendVideo(idrH265, 66000).ok());
    }
    FLUX_CHECK(g_mock.closeCalls == 1); // RAII destructor doesn't double-close!

    std::cout << "[PASS] testPeerConnectionAndSignaling\n";
}

void testAudioMix() {
    using fluxrtc::audio::AudioMixer;
    using fluxrtc::audio::MixAlgorithm;

    // 1. SaturatingSum with clamping & volume scaling
    {
        AudioMixer mixer(MixAlgorithm::SaturatingSum);
        std::vector<int16_t> dst = {20000, -25000, 1000};
        const std::vector<int16_t> src = {20000, -20000, 2000};
        mixer.mix(dst, src);
        FLUX_CHECK(dst[0] == 32767);
        FLUX_CHECK(dst[1] == -32768);
        FLUX_CHECK(dst[2] == 3000);

        mixer.setVolume(64); // Half volume (64 / 128)
        std::vector<int16_t> dst2 = {1000, 1000};
        const std::vector<int16_t> src2 = {2000, 4000};
        mixer.mix(dst2, src2);
        FLUX_CHECK(dst2[0] == 2000);
        FLUX_CHECK(dst2[1] == 3000);
    }

    // 2. Average
    {
        AudioMixer mixer(MixAlgorithm::Average);
        std::vector<int16_t> dst = {10000, -10000};
        const std::vector<int16_t> src = {20000, -30000};
        mixer.mix(dst, src);
        FLUX_CHECK(dst[0] == 15000);
        FLUX_CHECK(dst[1] == -20000);
    }

    // 3. SoftClip
    {
        AudioMixer mixer(MixAlgorithm::SoftClip);
        std::vector<int16_t> dst = {16384, -16384};
        const std::vector<int16_t> src = {16384, -16384};
        mixer.mix(dst, src);
        FLUX_CHECK(dst[0] > 24000 && dst[0] < 32767);
        FLUX_CHECK(dst[1] < -24000 && dst[1] > -32768);
    }

    // 4. AdaptiveGain: verifies persistent cross-frame gain state & reset()
    {
        AudioMixer mixer(MixAlgorithm::AdaptiveGain);
        FLUX_CHECK(mixer.adaptiveGain() == 1.0);

        std::vector<uint8_t> frame1 = {0x00, 0x60}; // 24576
        const std::vector<uint8_t> src1 = {0x00, 0x60};
        mixer.mixBytes(frame1, src1);
        const double gainAfterClip = mixer.adaptiveGain();
        FLUX_CHECK(gainAfterClip < 1.0); // State persisted across frame boundary!

        // Second frame continues smoothly with attenuated gain (no boundary pop)
        std::vector<int16_t> frame2 = {10000};
        const std::vector<int16_t> src2 = {10000};
        mixer.mix(frame2, src2);
        FLUX_CHECK(frame2[0] < 20000);

        mixer.reset();
        FLUX_CHECK(mixer.adaptiveGain() == 1.0);
    }

    std::cout << "[PASS] testAudioMix\n";
}

void testRefactoredBuffersAndUtils() {
    // 1. Audio channel conversion helpers
    {
        const std::vector<int16_t> mono = {1000, -2000, 32767};
        std::vector<int16_t> stereo(6, 0);
        FLUX_CHECK(fluxrtc::audio::monoToStereo(mono, stereo) == 3);
        FLUX_CHECK(stereo[0] == 1000 && stereo[1] == 1000);
        FLUX_CHECK(stereo[2] == -2000 && stereo[3] == -2000);
        FLUX_CHECK(stereo[4] == 32767 && stereo[5] == 32767);

        std::vector<int16_t> back(3, 0);
        FLUX_CHECK(fluxrtc::audio::stereoToMono(stereo, back) == 3);
        FLUX_CHECK(back[0] == 1000 && back[1] == -2000 && back[2] == 32767);
    }

    // 2. ByteRingBuffer (write, read, compaction, overflow guard, clear)
    {
        fluxrtc::ByteRingBuffer ring(8);
        FLUX_CHECK(ring.empty() && ring.capacity() == 8);
        const std::vector<uint8_t> a = {1, 2, 3, 4, 5};
        FLUX_CHECK(ring.write(a));
        FLUX_CHECK(ring.size() == 5);

        std::vector<uint8_t> out(3, 0);
        FLUX_CHECK(ring.read(out));
        FLUX_CHECK(out[0] == 1 && out[1] == 2 && out[2] == 3);
        FLUX_CHECK(ring.size() == 2);

        // Triggers internal compaction
        const std::vector<uint8_t> b = {6, 7, 8, 9, 10, 11};
        FLUX_CHECK(ring.write(b));
        FLUX_CHECK(ring.size() == 8);
        FLUX_CHECK(!ring.write(a)); // full

        std::vector<uint8_t> all(8, 0);
        FLUX_CHECK(ring.read(all));
        const std::vector<uint8_t> expected = {4, 5, 6, 7, 8, 9, 10, 11};
        FLUX_CHECK(all == expected);
        FLUX_CHECK(ring.empty());
    }

    // 3. FrameRingBuffer & EncodedVideoBuffer
    {
        fluxrtc::FrameRingBuffer fb(2, 16);
        uint8_t payload1[4] = {0xAA, 0xBB, 0xCC, 0xDD};
        FluxFrame f1{};
        f1.payload = payload1;
        f1.nb = 4;
        f1.pts = 12345;
        f1.frametype = FLUX_Frametype_I;

        FLUX_CHECK(fb.push(f1));
        FLUX_CHECK(fb.size() == 1);
        FLUX_CHECK(fb.nextTimestamp() == 12345);
        FLUX_CHECK(fb.peek() != nullptr && fb.peek()->nb == 4);

        uint8_t outBuf[16] = {};
        FluxFrame outF{};
        outF.payload = outBuf;
        FLUX_CHECK(fb.pop(outF));
        FLUX_CHECK(outF.nb == 4 && outF.pts == 12345 && outBuf[0] == 0xAA && outBuf[3] == 0xDD);
        FLUX_CHECK(fb.empty());

        fluxrtc::EncodedVideoBuffer evb(2);
        FLUX_CHECK(evb.push(f1));
        FluxFrame refF{};
        uint8_t* ptr = evb.popRef(refF);
        FLUX_CHECK(ptr != nullptr && refF.nb == 4 && ptr[1] == 0xBB);
        FLUX_CHECK(evb.empty());
    }

    // 4. Clean C++20 namespace utilities (fluxrtc::str / math / endian / fs / rtp)
    {
        FLUX_CHECK(fluxrtc::str::equalsIgnoreCase("FluxRTC", "fluxrtc"));
        FLUX_CHECK(!fluxrtc::str::equalsIgnoreCase("FluxRTC", "other"));
        FLUX_CHECK(!fluxrtc::str::equalsIgnoreCase("H26", "H264"));

        const auto tokens = fluxrtc::str::splitAny("a=b; c=d;;", "; ");
        FLUX_CHECK(tokens.size() == 2 && tokens[0] == "a=b" && tokens[1] == "c=d");
        FLUX_CHECK(fluxrtc::str::replace("a\r\nb\r\n", "\r\n", "\n") == "a\nb\n");

        char buf[32] = {};
        fluxrtc::str::formatUint(429496729u, buf, sizeof(buf));
        FLUX_CHECK(std::string(buf) == "429496729");
        FLUX_CHECK(fluxrtc::str::parseInt64("  -98765") == -98765);

        uint8_t be[4] = {};
        fluxrtc::endian::putBe32(reinterpret_cast<char*>(be), 0x12345678u);
        FLUX_CHECK(fluxrtc::endian::getBe32(be) == 0x12345678u);
        FLUX_CHECK(fluxrtc::endian::getBe16(be) == 0x1234u);

        FLUX_CHECK(fluxrtc::math::rtpSeqDistance(65535, 1) == 2);
        FLUX_CHECK(!fluxrtc::fs::currentPath().empty());
        const uint32_t ssrc1 = fluxrtc::rtp::generateSsrc();
        const uint32_t ssrc2 = fluxrtc::rtp::generateSsrc();
        FLUX_CHECK(ssrc2 == ssrc1 + 1);
    }

    std::cout << "[PASS] testRefactoredBuffersAndUtils\n";
}

} // namespace

int main() {
    testAnnexBHelpers();
    testAudioMix();
    testRefactoredBuffersAndUtils();
    testPeerConnectionAndSignaling();
    std::cout << "All FluxRTC C++20 SDK API tests PASSED!\n";
    return 0;
}
