//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
// Unit tests for FluxRTC STUN packet codecs, ICE classification/state machine,
// ICE agent candidate deduplication & pairing, and IpAddress utilities.
//
#include <ice/FluxIce.h>
#include <ice/FluxIceAgent.h>
#include <ice/FluxRtcSocket.h>
#include <ice/FluxRtcStun.h>
#include <internal/rtc/FluxPeerInfo.h>
#include <internal/ssl/FluxSsl.h>
#include <internal/util/buffer/FluxBuffer.h>
#include <internal/util/sys/FluxEndian.h>
#include <internal/util/sys/FluxSocket.h>
#include <rtc/FluxRtcSession.h>
#include <rtp/FluxRtp.h>
#include <sdp/FluxCandidate.h>

#include <array>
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

// Helper: verify RFC 5389 MESSAGE-INTEGRITY and FINGERPRINT trailing attributes
// on a complete STUN packet.
void verifyStunIntegrityAndFingerprint(const char* pkt, int32_t len, std::string_view password) {
    FLUX_CHECK(pkt != nullptr && len >= 20 + 24 + 8);
    const auto* bytes = reinterpret_cast<const uint8_t*>(pkt);

    // Header magic cookie & message length
    FLUX_CHECK(fluxrtc::endian::getBe32(bytes + 4) == kStunMagicCookie);
    const uint16_t msgLen = fluxrtc::endian::getBe16(bytes + 2);
    FLUX_CHECK(static_cast<int32_t>(msgLen) + 20 == len);

    // Trailing 8 bytes: FINGERPRINT (0x8028, len 4)
    const int32_t fpOffset = len - 8;
    FLUX_CHECK(fluxrtc::endian::getBe16(bytes + fpOffset) == static_cast<uint16_t>(StunFingerprint));
    FLUX_CHECK(fluxrtc::endian::getBe16(bytes + fpOffset + 2) == 4);
    const uint32_t encodedFp = fluxrtc::endian::getBe32(bytes + fpOffset + 4);
    const uint32_t expectedFp = fluxrtc::rtp::crc32Ieee(pkt, fpOffset, 0) ^ 0x5354554EU;
    FLUX_CHECK(encodedFp == expectedFp);

    // Preceding 24 bytes: MESSAGE-INTEGRITY (0x0008, len 20)
    const int32_t miOffset = fpOffset - 24;
    FLUX_CHECK(fluxrtc::endian::getBe16(bytes + miOffset) == static_cast<uint16_t>(StunMessageIntegrity));
    FLUX_CHECK(fluxrtc::endian::getBe16(bytes + miOffset + 2) == 20);

    // Per RFC 5389 Section 15.4, HMAC-SHA1 is computed over header+attrs up to
    // MESSAGE-INTEGRITY with the STUN message length adjusted to include MI (24 bytes)
    // and exclude FINGERPRINT (8 bytes).
    std::vector<uint8_t> hmacInput(bytes, bytes + miOffset);
    const uint16_t miMsgLen = static_cast<uint16_t>(miOffset - 20 + 24);
    hmacInput[2] = static_cast<uint8_t>((miMsgLen >> 8) & 0xFF);
    hmacInput[3] = static_cast<uint8_t>(miMsgLen & 0xFF);

    uint8_t expectedHmac[20]{};
    uint32_t expectedHmacLen = 0;
    FLUX_CHECK(fluxrtc::ssl::hmacEncode(
                   "sha1",
                   password,
                   std::string_view(reinterpret_cast<const char*>(hmacInput.data()), hmacInput.size()),
                   expectedHmac,
                   expectedHmacLen) == Flux_Ok);
    FLUX_CHECK(expectedHmacLen == 20);
    FLUX_CHECK(std::memcmp(bytes + miOffset + 4, expectedHmac, 20) == 0);
}

// In-process packet capture sink for FluxRtcSocket::setWriteHook (zero OS sockets).
struct CapturedPackets {
    std::vector<std::vector<uint8_t>> packets;
};

struct IceStateLog {
    int count = 0;
    int32_t lastUid = -1;
    FluxIceCandidateState lastState = FluxIceNew;
};

// Lightweight RAII harness owning a FluxRtcSession + hooked FluxRtcSocket without
// opening or binding any OS network socket.
struct IceHarness {
    FluxPeerInfo peerInfo{};
    FluxPeerCallback peerCallback{};
    FluxRtcSocket sock{};
    FluxRtcSession rtcSession{};
    CapturedPackets captured{};
    IceStateLog stateLog{};

    explicit IceHarness(bool controlled, int32_t uid = 42) {
        fluxrtc::initPeerInfo(peerInfo);
        peerInfo.uid = uid;
        peerInfo.familyType = Flux_IpFamilyType_IPV4;
        peerInfo.rtc.iceCandidateType = FluxIceHost;
        peerInfo.rtc.rtcLocalPort = 20000;
        peerInfo.rtc.rtcSocketProtocol = Flux_Socket_Protocol_Udp;

        peerCallback.iceCallback.onIceStateChange = [this](int32_t cbUid, FluxIceCandidateState state) {
            ++stateLog.count;
            stateLog.lastUid = cbUid;
            stateLog.lastState = state;
        };

        sock.session.familyType = Flux_IpFamilyType_IPV4;
        sock.session.socketProtocol = Flux_Socket_Protocol_Udp;
        sock.session.remote_addr.set("198.51.100.42", 45678,
                                     Flux_IpFamilyType_IPV4, Flux_Socket_Protocol_Udp);
        sock.setWriteHook([this](char* data, int32_t nb) -> int32_t {
            if (data == nullptr || nb <= 0) {
                return ERROR_RTC_SOCKET;
            }
            captured.packets.emplace_back(reinterpret_cast<const uint8_t*>(data),
                                          reinterpret_cast<const uint8_t*>(data) + nb);
            return Flux_Ok;
        });

        rtcSession.isControlled = controlled ? fluxtrue : fluxfalse;
        rtcSession.context.peerInfo = &peerInfo;
        rtcSession.context.sock = &sock;

        rtcSession.ice.init(&rtcSession, &peerInfo, &peerCallback, nullptr, nullptr);
        std::strcpy(rtcSession.ice.session.local_ufrag, "locU");
        std::strcpy(rtcSession.ice.session.remote_ufrag, "remUfrag");
        std::strcpy(rtcSession.ice.session.localIcePwd, "localIceSecretPassword24");
        std::strcpy(rtcSession.ice.session.remoteIcePwd, "remoteIceSecretPassword2");
    }

    ~IceHarness() {
        rtcSession.ice.destroy();
        // Detach stack-owned pointers before FluxRtcContext destructor runs.
        rtcSession.context.sock = nullptr;
        rtcSession.context.peerInfo = nullptr;
    }
};

// ---------------------------------------------------------------------------
// 1. FluxStunLib attribute encoding & RFC 5389 padding / XOR address rules
// ---------------------------------------------------------------------------
void testStunAttributes() {
    // Header encoding
    char hdrBuf[64]{};
    fluxrtc::ByteBuffer hdrStream;
    hdrStream.reset(hdrBuf, sizeof(hdrBuf));
    FluxStunPacket hdrPkt{};
    hdrPkt.message_type = StunAllocate;
    FLUX_CHECK(FluxStunLib::encodeHeader(&hdrPkt, &hdrStream, 32) == Flux_Ok);
    FLUX_CHECK(hdrStream.pos() == 20);
    const auto* hb = reinterpret_cast<const uint8_t*>(hdrBuf);
    FLUX_CHECK(fluxrtc::endian::getBe16(hb) == StunAllocate);
    FLUX_CHECK(fluxrtc::endian::getBe16(hb + 2) == 32);
    FLUX_CHECK(fluxrtc::endian::getBe32(hb + 4) == kStunMagicCookie);
    FLUX_CHECK(std::strlen(hdrPkt.transcation_id) == FluxStunTranscationIdLen);
    FLUX_CHECK(std::memcmp(hb + 8, hdrPkt.transcation_id, 12) == 0);

    // Variable-length string attributes: verify 4-byte padding alignment for lengths 1, 3, 4, 5
    struct StrAttrCase {
        const char* val;
        uint32_t expectedLen;
    };
    const StrAttrCase cases[] = {
        {"a", 4 + 4},
        {"abc", 4 + 4},
        {"abcd", 4 + 4},
        {"abcde", 4 + 8},
    };
    for (const auto& c : cases) {
        char* out = nullptr;
        std::string mutableVal(c.val);
        const uint32_t n = FluxStunLib::encodeUsername(mutableVal.data(), &out);
        FLUX_CHECK(n == c.expectedLen);
        FLUX_CHECK(out != nullptr);
        const auto* ub = reinterpret_cast<const uint8_t*>(out);
        FLUX_CHECK(fluxrtc::endian::getBe16(ub) == StunUsername);
        FLUX_CHECK(fluxrtc::endian::getBe16(ub + 2) == static_cast<uint16_t>(mutableVal.size()));
        FLUX_CHECK(std::memcmp(ub + 4, mutableVal.data(), mutableVal.size()) == 0);
        for (uint32_t i = 4 + static_cast<uint32_t>(mutableVal.size()); i < n; ++i) {
            FLUX_CHECK(ub[i] == 0);
        }
        std::free(out);
    }

    // Password, Realm, Nonce, Data, Lifetime, ChannelNumber, Transport
    {
        char* out = nullptr;
        char pwd[] = "secret";
        const uint32_t n = FluxStunLib::encodePassword(pwd, &out);
        FLUX_CHECK(n == 12);  // 4 header + 6 bytes + 2 padding
        FLUX_CHECK(fluxrtc::endian::getBe16(reinterpret_cast<uint8_t*>(out)) == StunPassword);
        FLUX_CHECK(fluxrtc::endian::getBe16(reinterpret_cast<uint8_t*>(out + 2)) == 6);
        std::free(out);
    }
    {
        char* out = nullptr;
        char realm[] = "fluxrtc.org";
        const uint32_t n = FluxStunLib::encodeRealm(realm, &out);
        FLUX_CHECK(n == 16);
        FLUX_CHECK(fluxrtc::endian::getBe16(reinterpret_cast<uint8_t*>(out)) == StunRealm);
        FLUX_CHECK(fluxrtc::endian::getBe16(reinterpret_cast<uint8_t*>(out + 2)) == 11);
        std::free(out);
    }
    {
        char* out = nullptr;
        char nonce[] = {0x01, 0x02, 0x03, 0x04, 0x05};
        const uint32_t n = FluxStunLib::encodeNonce(nonce, 5, &out);
        FLUX_CHECK(n == 12);
        FLUX_CHECK(fluxrtc::endian::getBe16(reinterpret_cast<uint8_t*>(out)) == StunNonce);
        FLUX_CHECK(fluxrtc::endian::getBe16(reinterpret_cast<uint8_t*>(out + 2)) == 5);
        std::free(out);
    }
    {
        char* out = nullptr;
        char data[] = "hi";
        const uint32_t n = FluxStunLib::encodeData(data, &out);
        FLUX_CHECK(n == 8);
        FLUX_CHECK(fluxrtc::endian::getBe16(reinterpret_cast<uint8_t*>(out)) == StunData);
        std::free(out);
    }
    {
        char* out = nullptr;
        const uint32_t n = FluxStunLib::encodeLifetime(600, &out);
        FLUX_CHECK(n == 8);
        FLUX_CHECK(fluxrtc::endian::getBe16(reinterpret_cast<uint8_t*>(out)) == StunLifetime);
        FLUX_CHECK(fluxrtc::endian::getBe32(reinterpret_cast<uint8_t*>(out + 4)) == 600U);
        std::free(out);
    }
    {
        char* out = nullptr;
        const uint32_t n = FluxStunLib::encodeChannelNumber(0x4001, &out);
        FLUX_CHECK(n == 8);
        FLUX_CHECK(fluxrtc::endian::getBe16(reinterpret_cast<uint8_t*>(out)) == StunChannelNumber);
        FLUX_CHECK(fluxrtc::endian::getBe16(reinterpret_cast<uint8_t*>(out + 4)) == 0x4001);
        FLUX_CHECK(fluxrtc::endian::getBe16(reinterpret_cast<uint8_t*>(out + 6)) == 0);
        std::free(out);
    }
    {
        char* out = nullptr;
        const uint32_t n = FluxStunLib::encodeTransport(0x11, &out);  // UDP
        FLUX_CHECK(n == 8);
        FLUX_CHECK(fluxrtc::endian::getBe16(reinterpret_cast<uint8_t*>(out)) == StunRequestTransport);
        FLUX_CHECK(static_cast<uint8_t>(out[4]) == 0x11);
        std::free(out);
    }

    // XOR-PEER-ADDRESS and XOR-MAPPED-ADDRESS RFC 5389 wire format verification
    // 192.168.1.10 (0xC0A8010A) ^ 0x2112A442 = 0xE1BAA548
    // port 54321 (0xD431) ^ 0x2112 = 0xF523
    fluxrtc::net::IpAddress addr{};
    addr.set("192.168.1.10", 54321, Flux_IpFamilyType_IPV4, Flux_Socket_Protocol_Udp);

    {
        char* peerAttr = nullptr;
        const uint32_t n = FluxStunLib::encodePeerAddressIpv4(&addr, &peerAttr);
        FLUX_CHECK(n == 12);
        const auto* pb = reinterpret_cast<const uint8_t*>(peerAttr);
        FLUX_CHECK(fluxrtc::endian::getBe16(pb) == StunXorPeerAddress);
        FLUX_CHECK(fluxrtc::endian::getBe16(pb + 2) == 8);
        FLUX_CHECK(pb[4] == 0 && pb[5] == 1);  // reserved=0, family=IPv4(1)
        FLUX_CHECK(fluxrtc::endian::getBe16(pb + 6) == 0xF523U);
        FLUX_CHECK(fluxrtc::endian::getBe32(pb + 8) == 0xE1BAA548U);
        std::free(peerAttr);
    }
    {
        FluxStunPacket pkt{};
        pkt.address = addr;
        char* mappedAttr = nullptr;
        const uint32_t n = FluxStunLib::encodeMappedAddressIpv4(&pkt, &mappedAttr);
        FLUX_CHECK(n == 12);
        const auto* mb = reinterpret_cast<const uint8_t*>(mappedAttr);
        FLUX_CHECK(fluxrtc::endian::getBe16(mb) == StunXorMappedAddress);
        FLUX_CHECK(fluxrtc::endian::getBe16(mb + 2) == 8);
        FLUX_CHECK(mb[4] == 0 && mb[5] == 1);
        FLUX_CHECK(fluxrtc::endian::getBe16(mb + 6) == 0xF523U);
        FLUX_CHECK(fluxrtc::endian::getBe32(mb + 8) == 0xE1BAA548U);
        std::free(mappedAttr);
    }

    // HMAC & Fingerprint standalone helpers
    {
        char msg[] = "0123456789abcdef0123";
        fluxrtc::ByteBuffer s;
        s.reset(msg, sizeof(msg) - 1);
        s.skip(sizeof(msg) - 1);

        char* hmacAttr = nullptr;
        char pwd[] = "mykey";
        const uint32_t hn = FluxStunLib::encodeHmac(&s, pwd, &hmacAttr);
        FLUX_CHECK(hn == 24);
        FLUX_CHECK(fluxrtc::endian::getBe16(reinterpret_cast<uint8_t*>(hmacAttr)) == StunMessageIntegrity);
        FLUX_CHECK(fluxrtc::endian::getBe16(reinterpret_cast<uint8_t*>(hmacAttr + 2)) == 20);
        std::free(hmacAttr);

        char* fpAttr = nullptr;
        const uint32_t fn = FluxStunLib::encodeFingerprint(&s, &fpAttr);
        FLUX_CHECK(fn == 8);
        FLUX_CHECK(fluxrtc::endian::getBe16(reinterpret_cast<uint8_t*>(fpAttr)) == static_cast<uint16_t>(StunFingerprint));
        const uint32_t expectFp = fluxrtc::rtp::crc32Ieee(msg, sizeof(msg) - 1, 0) ^ 0x5354554EU;
        FLUX_CHECK(fluxrtc::endian::getBe32(reinterpret_cast<uint8_t*>(fpAttr + 4)) == expectFp);
        std::free(fpAttr);
    }
}

// ---------------------------------------------------------------------------
// 2. STUN Binding Request / Response roundtrip + HMAC & Fingerprint check
// ---------------------------------------------------------------------------
void testStunRequestResponseRoundtrip() {
    IceHarness harness(/*controlled=*/false);
    char tid[13] = "TxId01234567";

    // Binding Request
    char* reqBuf = nullptr;
    int32_t reqLen = 0;
    FLUX_CHECK(FluxRtcStun::getRequestStunPacket(
                   &harness.rtcSession, tid,
                   harness.rtcSession.ice.session.remoteIcePwd,
                   &reqBuf, &reqLen) == Flux_Ok);
    FLUX_CHECK(reqBuf != nullptr && reqLen > 20);
    verifyStunIntegrityAndFingerprint(reqBuf, reqLen, harness.rtcSession.ice.session.remoteIcePwd);

    FluxStunPacket decodedReq{};
    FLUX_CHECK(FluxRtcStun::decode(&decodedReq, reqBuf, reqLen) == Flux_Ok);
    FLUX_CHECK(decodedReq.message_type == StunBindingRequest);
    FLUX_CHECK(std::memcmp(decodedReq.transcation_id, tid, 12) == 0);
    FLUX_CHECK(std::string(decodedReq.username) == "remUfrag:locU");
    FLUX_CHECK(std::string(decodedReq.local_ufrag) == "remUfrag");
    FLUX_CHECK(std::string(decodedReq.remote_ufrag) == "locU");
    FLUX_CHECK(decodedReq.use_candidate == fluxtrue);
    FLUX_CHECK(decodedReq.ice_controlling == fluxtrue);
    FLUX_CHECK(decodedReq.ice_controlled == fluxfalse);
    std::free(reqBuf);

    // Binding Success Response with asymmetric IPv4 address (192.168.10.25:51234)
    fluxrtc::net::IpAddress mappedAddr{};
    mappedAddr.set("192.168.10.25", 51234, Flux_IpFamilyType_IPV4, Flux_Socket_Protocol_Udp);

    char* respBuf = nullptr;
    int32_t respLen = 0;
    FLUX_CHECK(FluxRtcStun::getResponseStunPacket(
                   &harness.rtcSession, tid, &mappedAddr,
                   &respBuf, &respLen) == Flux_Ok);
    FLUX_CHECK(respBuf != nullptr && respLen > 20);
    verifyStunIntegrityAndFingerprint(respBuf, respLen, harness.rtcSession.ice.session.localIcePwd);

    FluxStunPacket decodedResp{};
    FLUX_CHECK(FluxRtcStun::decode(&decodedResp, respBuf, respLen) == Flux_Ok);
    FLUX_CHECK(decodedResp.message_type == StunBindingSuccessResponse);
    FLUX_CHECK(std::memcmp(decodedResp.transcation_id, tid, 12) == 0);
    FLUX_CHECK(decodedResp.address.ipString() == "192.168.10.25");
    FLUX_CHECK(decodedResp.address.port() == 51234);

    // decodeStunServer path must produce identical XOR-MAPPED-ADDRESS
    FluxStunPacket decodedSrv{};
    FLUX_CHECK(FluxRtcStun::decodeStunServer(&decodedSrv, respBuf, respLen) == Flux_Ok);
    FLUX_CHECK(decodedSrv.message_type == StunBindingSuccessResponse);
    FLUX_CHECK(decodedSrv.address.ipString() == "192.168.10.25");
    FLUX_CHECK(decodedSrv.address.port() == 51234);
    std::free(respBuf);
}

// ---------------------------------------------------------------------------
// 3. STUN error handling & ICE-CONTROLLED attribute decoding
// ---------------------------------------------------------------------------
void testStunDecodeErrorsAndAttributes() {
    FluxStunPacket pkt{};

    // Truncated header (< 20 bytes)
    char shortBuf[12]{};
    FLUX_CHECK(FluxRtcStun::decode(&pkt, shortBuf, sizeof(shortBuf)) == ERROR_RTC_STUN);
    FLUX_CHECK(FluxRtcStun::decodeStunServer(&pkt, shortBuf, sizeof(shortBuf)) == ERROR_RTC_STUN);

    // Header length mismatch
    char badLenBuf[24]{};
    fluxrtc::ByteBuffer s;
    s.reset(badLenBuf, sizeof(badLenBuf));
    s.writeBe16(StunBindingRequest);
    s.writeBe16(100);  // claims 100 bytes of attributes, only 4 exist
    s.writeBe32(kStunMagicCookie);
    s.writeBytes("123456789012", 12);
    FLUX_CHECK(FluxRtcStun::decode(&pkt, badLenBuf, sizeof(badLenBuf)) == ERROR_RTC_STUN);

    // Truncated attribute value inside valid header length
    char badAttrBuf[28]{};
    s.reset(badAttrBuf, sizeof(badAttrBuf));
    s.writeBe16(StunBindingRequest);
    s.writeBe16(8);
    s.writeBe32(kStunMagicCookie);
    s.writeBytes("123456789012", 12);
    s.writeBe16(StunUsername);
    s.writeBe16(16);  // exceeds remaining 4 bytes
    s.writeBe32(0);
    FLUX_CHECK(FluxRtcStun::decode(&pkt, badAttrBuf, sizeof(badAttrBuf)) == ERROR_RTC_STUN);

    // Hand-crafted packet containing ICE-CONTROLLED (0x8029)
    char controlledBuf[32]{};
    s.reset(controlledBuf, sizeof(controlledBuf));
    s.writeBe16(StunBindingRequest);
    s.writeBe16(12);
    s.writeBe32(kStunMagicCookie);
    s.writeBytes("Controlled01", 12);
    s.writeBe16(static_cast<int16_t>(StunIceControlled));
    s.writeBe16(8);
    s.writeBe64(0x0102030405060708ULL);

    FluxStunPacket decoded{};
    FLUX_CHECK(FluxRtcStun::decode(&decoded, controlledBuf, sizeof(controlledBuf)) == Flux_Ok);
    FLUX_CHECK(decoded.ice_controlled == fluxtrue);
    FLUX_CHECK(decoded.ice_controlling == fluxfalse);
    FLUX_CHECK(std::memcmp(decoded.transcation_id, "Controlled01", 12) == 0);
}

// ---------------------------------------------------------------------------
// 4. FluxIce packet classification, STUN request/response & state callbacks
// ---------------------------------------------------------------------------
void testFluxIceFlow() {
    IceHarness controlling(/*controlled=*/false, /*uid=*/101);
    IceHarness controlled(/*controlled=*/true, /*uid=*/202);

    const char stunReqBytes[4] = {0x00, 0x01, 0x00, 0x00};
    const char stunRespBytes[4] = {0x01, 0x01, 0x00, 0x00};
    const char rtpBytes[4] = {static_cast<char>(0x80), 0x60, 0x00, 0x01};
    const char dtlsBytes[4] = {0x16, static_cast<char>(0xFE), static_cast<char>(0xFD), 0x00};

    // Classification depends on ICE role
    FLUX_CHECK(controlling.rtcSession.ice.isStunRtp(nullptr, 4) == fluxfalse);
    FLUX_CHECK(controlling.rtcSession.ice.isStunRtp(stunRespBytes, 1) == fluxfalse);
    FLUX_CHECK(controlling.rtcSession.ice.isStunRtp(stunRespBytes, 4) == fluxtrue);
    FLUX_CHECK(controlling.rtcSession.ice.isStunRtp(stunReqBytes, 4) == fluxfalse);
    FLUX_CHECK(controlling.rtcSession.ice.isStunRtp(rtpBytes, 4) == fluxfalse);
    FLUX_CHECK(controlling.rtcSession.ice.isStunRtp(dtlsBytes, 4) == fluxfalse);

    FLUX_CHECK(controlled.rtcSession.ice.isStunRtp(stunReqBytes, 4) == fluxtrue);
    FLUX_CHECK(controlled.rtcSession.ice.isStunRtp(stunRespBytes, 4) == fluxfalse);

    // Controlling side creates & sends STUN Binding Request via hooked socket
    FLUX_CHECK(FluxRtcStun::createRequestStunPacket(
                   &controlling.rtcSession,
                   controlling.rtcSession.ice.session.remoteIcePwd) == Flux_Ok);
    FLUX_CHECK(controlling.rtcSession.ice.sendRequestStun() == Flux_Ok);
    FLUX_CHECK(controlling.captured.packets.size() == 1);

    // Feed that STUN Request into controlled peer -> must send back STUN Binding Response
    auto& reqWire = controlling.captured.packets[0];
    FLUX_CHECK(controlled.rtcSession.ice.onStunRtp(
                   reinterpret_cast<char*>(reqWire.data()),
                   static_cast<int32_t>(reqWire.size())) == Flux_Ok);
    FLUX_CHECK(controlled.captured.packets.size() == 1);

    auto& respWire = controlled.captured.packets[0];
    FluxStunPacket parsedReq{};
    FluxStunPacket parsedResp{};
    FLUX_CHECK(FluxRtcStun::decode(&parsedReq,
                                   reinterpret_cast<char*>(reqWire.data()),
                                   static_cast<int32_t>(reqWire.size())) == Flux_Ok);
    FLUX_CHECK(FluxRtcStun::decode(&parsedResp,
                                   reinterpret_cast<char*>(respWire.data()),
                                   static_cast<int32_t>(respWire.size())) == Flux_Ok);
    FLUX_CHECK(parsedResp.message_type == StunBindingSuccessResponse);
    FLUX_CHECK(std::memcmp(parsedResp.transcation_id, parsedReq.transcation_id, 12) == 0);
    FLUX_CHECK(parsedResp.address.ipString() == "198.51.100.42");
    FLUX_CHECK(parsedResp.address.port() == 45678);

    // Feed STUN Response back to controlling peer -> ICE transitions New -> Success once
    FLUX_CHECK(controlling.rtcSession.ice.session.iceState == FluxIceNew);
    FLUX_CHECK(controlling.rtcSession.ice.onStunRtp(
                   reinterpret_cast<char*>(respWire.data()),
                   static_cast<int32_t>(respWire.size())) == Flux_Ok);
    FLUX_CHECK(controlling.rtcSession.ice.session.iceState == FluxIceSuccess);
    FLUX_CHECK(controlling.stateLog.count == 1);
    FLUX_CHECK(controlling.stateLog.lastUid == 101);
    FLUX_CHECK(controlling.stateLog.lastState == FluxIceSuccess);

    // Second response must not re-fire state transition callback
    FLUX_CHECK(controlling.rtcSession.ice.onStunRtp(
                   reinterpret_cast<char*>(respWire.data()),
                   static_cast<int32_t>(respWire.size())) == Flux_Ok);
    FLUX_CHECK(controlling.stateLog.count == 1);

    // STUN server response path updates server.stunAddress & clears stunRequesting
    controlling.sock.session.stunRequesting = fluxtrue;
    controlling.rtcSession.ice.session.server.stunRequestOk = fluxfalse;
    FLUX_CHECK(controlling.rtcSession.ice.onStunResponse(
                   reinterpret_cast<char*>(respWire.data()),
                   static_cast<int32_t>(respWire.size())) == Flux_Ok);
    FLUX_CHECK(controlling.rtcSession.ice.session.server.stunRequestOk == fluxtrue);
    FLUX_CHECK(controlling.sock.session.stunRequesting == fluxfalse);
    FLUX_CHECK(controlling.rtcSession.ice.session.server.stunAddress.ipString() == "198.51.100.42");
    FLUX_CHECK(controlling.rtcSession.ice.session.server.stunAddress.port() == 45678);

    // Null / invalid payload error paths
    FLUX_CHECK(controlling.rtcSession.ice.onStunRtp(nullptr, 0) == ERROR_RTC_ICE_STUN);
    char garbage[8] = {1, 2, 3, 4, 5, 6, 7, 8};
    FLUX_CHECK(controlling.rtcSession.ice.onStunRtp(garbage, sizeof(garbage)) == ERROR_RTC_ICE_STUN);
    FLUX_CHECK(controlling.rtcSession.ice.onStunResponse(garbage, sizeof(garbage)) == ERROR_RTC_ICE_STUN);

    // Host candidate mode rejects STUN server discovery
    FLUX_CHECK(controlling.rtcSession.ice.requestStunServer() == ERROR_RTC_STUN);
}

// ---------------------------------------------------------------------------
// 5. FluxIceAgent candidate management, deduplication & server/client pairing
// ---------------------------------------------------------------------------
void testIceAgentCandidatesAndPairing() {
    IceHarness harness(/*controlled=*/true);
    FluxIce& ice = harness.rtcSession.ice;

    // Invalid inputs rejected
    FLUX_CHECK(ice.addIceCandidate(nullptr) == ERROR_RTC_ICE);
    FLUX_CHECK(ice.addSdpCandidate(nullptr) == ERROR_RTC_ICE);
    FLUX_CHECK(ice.addIceCandidate2(nullptr) == ERROR_RTC_ICE);

    char badJson[] = "{not valid json";
    FLUX_CHECK(ice.addIceCandidate(badJson) == ERROR_RTC_ICE);
    char missingKey[] = R"({"sdpMid":"0"})";
    FLUX_CHECK(ice.addIceCandidate(missingKey) == ERROR_RTC_ICE);

    // Add 1st remote candidate via JSON
    std::string candJson1 =
        R"({"candidate":"candidate:1 1 udp 2122260223 10.0.0.10 50001 typ host generation 0","sdpMid":"0","sdpMLineIndex":0})";
    FLUX_CHECK(ice.addIceCandidate(candJson1.data()) == Flux_Ok);

    // Duplicate endpoint must be ignored (returns OK without adding a duplicate entry)
    FLUX_CHECK(ice.addIceCandidate(candJson1.data()) == Flux_Ok);

    // Add 2nd remote candidate via FluxCandidate struct
    FluxCandidate cand2{};
    FLUX_CHECK(cand2.parse("2 1 udp 1686052607 10.0.0.20 50002 typ srflx",
                           Flux_IpFamilyType_IPV4) == Flux_Ok);
    FLUX_CHECK(ice.addSdpCandidate(&cand2) == Flux_Ok);

    // Add 3rd remote candidate via raw IpAddress (peer reflexive)
    fluxrtc::net::IpAddress prflxAddr{};
    prflxAddr.set("10.0.0.30", 50003, Flux_IpFamilyType_IPV4, Flux_Socket_Protocol_Udp);
    FLUX_CHECK(ice.addIceCandidate2(&prflxAddr) == Flux_Ok);

    // First remote candidate is returned for TURN bootstrap
    FluxCandidate* firstRemote = ice.session.agent.getRemoteCandidateByTurn();
    FLUX_CHECK(firstRemote != nullptr);
    FLUX_CHECK(firstRemote->address.ipString() == "10.0.0.10");
    FLUX_CHECK(firstRemote->address.port() == 50001);

    // Server-side pairing: non-matching address must NOT pair!
    FluxStunPacket unmatchedReq{};
    unmatchedReq.address.set("10.0.0.99", 59999, Flux_IpFamilyType_IPV4, Flux_Socket_Protocol_Udp);
    FLUX_CHECK(ice.session.agent.onServerStun(&unmatchedReq) == Flux_Ok);
    FLUX_CHECK(ice.session.isPaired == fluxfalse);

    // Matching 2nd candidate address must pair with turnUid == 1
    FluxStunPacket matchedReq{};
    matchedReq.address.set("10.0.0.20", 50002, Flux_IpFamilyType_IPV4, Flux_Socket_Protocol_Udp);
    FLUX_CHECK(ice.session.agent.onServerStun(&matchedReq) == Flux_Ok);
    FLUX_CHECK(ice.session.isPaired == fluxtrue);
    FLUX_CHECK(ice.session.turnUid == 1);

    // Client-side onStun with non-matching TID when unpaired does not pair
    IceHarness clientHarness(/*controlled=*/false);
    fluxrtc::net::IpAddress peerIp{};
    peerIp.set("192.0.2.5", 3478, Flux_IpFamilyType_IPV4, Flux_Socket_Protocol_Udp);
    FLUX_CHECK(clientHarness.rtcSession.ice.addIceCandidate2(&peerIp) == Flux_Ok);

    FluxStunPacket wrongTidResp{};
    std::memcpy(wrongTidResp.transcation_id, "zzzzzzzzzzzz", 12);
    FLUX_CHECK(clientHarness.rtcSession.ice.session.agent.onStun(&wrongTidResp) == Flux_Ok);
    FLUX_CHECK(clientHarness.rtcSession.ice.session.isPaired == fluxfalse);
}

// ---------------------------------------------------------------------------
// 6. fluxrtc::net::IpAddress & local IP filter utilities
// ---------------------------------------------------------------------------
void testIpAddressUtilities() {
    fluxrtc::net::IpAddress a{};
    a.set("192.168.100.5", 12345, Flux_IpFamilyType_IPV4, Flux_Socket_Protocol_Udp);
    FLUX_CHECK(a.family() == Flux_IpFamilyType_IPV4);
    FLUX_CHECK(a.protocol() == Flux_Socket_Protocol_Udp);
    FLUX_CHECK(a.ipString() == "192.168.100.5");
    FLUX_CHECK(a.port() == 12345);
    FLUX_CHECK(a.networkPort() == flux_htons(12345));

    fluxrtc::net::IpAddress b{};
    b.setIPv4Network(a.ipv4(), a.networkPort(), Flux_Socket_Protocol_Udp);
    FLUX_CHECK(a == b);
    FLUX_CHECK(a.equalsEndpoint(b));

    b.setPort(12346);
    FLUX_CHECK(!(a == b));
    FLUX_CHECK(b.port() == 12346);

    // IPv6 endpoint roundtrip & equality
    fluxrtc::net::IpAddress v6a{};
    fluxrtc::net::IpAddress v6b{};
    v6a.set("2001:db8::1", 5004, Flux_IpFamilyType_IPV6, Flux_Socket_Protocol_Udp);
    v6b.set("2001:0db8:0000:0000:0000:0000:0000:0001", 5004,
            Flux_IpFamilyType_IPV6, Flux_Socket_Protocol_Udp);
    FLUX_CHECK(v6a == v6b);
    FLUX_CHECK(v6a.port() == 5004);
    FLUX_CHECK(!(v6a == a));

    // Local IP usability filter
    FLUX_CHECK(!fluxrtc::net::isUsableLocalIp("127.0.0.1"));
    FLUX_CHECK(!fluxrtc::net::isUsableLocalIp("169.254.1.2"));
    FLUX_CHECK(fluxrtc::net::isUsableLocalIp("192.168.1.20"));
    FLUX_CHECK(fluxrtc::net::isUsableLocalIp("10.0.0.5"));
}

}  // namespace

int main() {
    testStunAttributes();
    testStunRequestResponseRoundtrip();
    testStunDecodeErrorsAndAttributes();
    testFluxIceFlow();
    testIceAgentCandidatesAndPairing();
    testIpAddressUtilities();

    std::cout << "[PASS] test_ice_stun (all 6 test suites passed)\n";
    return 0;
}
