//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
// Unit tests for FluxRTC SSL primitives (HMAC/MD5/Certificate), SRTP/SRTCP
// protection & anti-replay, and full in-process DTLS 1.2 Client<->Server handshake
// with automatic SRTP key export and Close Notify alert delivery.
//
#include <ice/FluxRtcSocket.h>
#include <internal/ssl/FluxSsl.h>
#include <internal/util/sys/FluxEndian.h>
#include <internal/util/sys/FluxSRtp.h>
#include <ssl/FluxRtcDtls.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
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

std::string toLowerHex(const uint8_t* data, size_t len) {
    std::string out;
    out.reserve(len * 2);
    for (size_t i = 0; i < len; ++i) {
        char buf[4]{};
        std::snprintf(buf, sizeof(buf), "%02x", data[i]);
        out.append(buf, 2);
    }
    return out;
}

// Build a minimal valid RTP packet (12-byte header + payload).
std::vector<uint8_t> makeRtpPacket(uint16_t seq, uint32_t ts, uint32_t ssrc,
                                   const std::string& payload) {
    std::vector<uint8_t> pkt(12 + payload.size(), 0);
    auto* raw = reinterpret_cast<char*>(pkt.data());
    pkt[0] = 0x80;  // V=2, P=0, X=0, CC=0
    pkt[1] = 0x60;  // M=0, PT=96
    fluxrtc::endian::putBe16(raw + 2, seq);
    fluxrtc::endian::putBe32(raw + 4, ts);
    fluxrtc::endian::putBe32(raw + 8, ssrc);
    std::memcpy(pkt.data() + 12, payload.data(), payload.size());
    return pkt;
}

// Build a minimal valid RTCP Sender Report packet (28 bytes).
std::vector<uint8_t> makeRtcpSrPacket(uint32_t ssrc, uint32_t packetCount, uint32_t octetCount) {
    std::vector<uint8_t> pkt(28, 0);
    auto* raw = reinterpret_cast<char*>(pkt.data());
    pkt[0] = 0x80;  // V=2, P=0, RC=0
    pkt[1] = 200;   // PT=SR
    fluxrtc::endian::putBe16(raw + 2, 6);  // length in 32-bit words minus 1
    fluxrtc::endian::putBe32(raw + 4, ssrc);
    fluxrtc::endian::putBe32(raw + 8, 0x11223344U);   // NTP MSW
    fluxrtc::endian::putBe32(raw + 12, 0x55667788U);  // NTP LSW
    fluxrtc::endian::putBe32(raw + 16, 90000U);       // RTP timestamp
    fluxrtc::endian::putBe32(raw + 20, packetCount);
    fluxrtc::endian::putBe32(raw + 24, octetCount);
    return pkt;
}

// ---------------------------------------------------------------------------
// 1. SSL Crypto Primitives: RFC 2202 / 4231 HMAC & RFC 1321 MD5
// ---------------------------------------------------------------------------
void testSslCryptoPrimitives() {
    uint8_t out[64]{};
    uint32_t outLen = 0;

    // RFC 2202 Test Case 2 (HMAC-SHA1)
    FLUX_CHECK(fluxrtc::ssl::hmacEncode("sha1", "Jefe", "what do ya want for nothing?",
                                        out, outLen) == Flux_Ok);
    FLUX_CHECK(outLen == 20);
    FLUX_CHECK(toLowerHex(out, outLen) == "effcdf6ae5eb2fa2d27416d5f184df9c259a7c79");

    // RFC 4231 Test Case 2 (HMAC-SHA256)
    FLUX_CHECK(fluxrtc::ssl::hmacEncode("sha256", "Jefe", "what do ya want for nothing?",
                                        out, outLen) == Flux_Ok);
    FLUX_CHECK(outLen == 32);
    FLUX_CHECK(toLowerHex(out, outLen) ==
               "5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843");

    // RFC 2202 Test Case 2 (HMAC-MD5)
    FLUX_CHECK(fluxrtc::ssl::hmacEncode("md5", "Jefe", "what do ya want for nothing?",
                                        out, outLen) == Flux_Ok);
    FLUX_CHECK(outLen == 16);
    FLUX_CHECK(toLowerHex(out, outLen) == "750c783e6ab0b503eaa86e310a5db738");

    // Unknown algorithm fails cleanly
    outLen = 99;
    FLUX_CHECK(fluxrtc::ssl::hmacEncode("unknown-hash", "k", "v", out, outLen) != Flux_Ok);
    FLUX_CHECK(outLen == 0);

    // RFC 1321 MD5 test vectors
    uint8_t md5Out[16]{};
    FLUX_CHECK(fluxrtc::ssl::md5(reinterpret_cast<const uint8_t*>(""), 0, md5Out) == Flux_Ok);
    FLUX_CHECK(toLowerHex(md5Out, 16) == "d41d8cd98f00b204e9800998ecf8427e");

    const char* abc = "abc";
    FLUX_CHECK(fluxrtc::ssl::md5(reinterpret_cast<const uint8_t*>(abc), 3, md5Out) == Flux_Ok);
    FLUX_CHECK(toLowerHex(md5Out, 16) == "900150983cd24fb0d6963f7d28e17f72");
}

// ---------------------------------------------------------------------------
// 2. Certificate generation, SHA-256 fingerprint format & GlobalCertificate pool
// ---------------------------------------------------------------------------
void testCertificateAndGlobalPool() {
    fluxrtc::ssl::Certificate cert;
    FLUX_CHECK(!cert.isValid());
    FLUX_CHECK(cert.fingerprint().empty());

    FLUX_CHECK(cert.generate() == Flux_Ok);
    FLUX_CHECK(cert.isValid());
    FLUX_CHECK(cert.ecdsaMode());
    FLUX_CHECK(cert.nativeCert() != nullptr);
    FLUX_CHECK(cert.nativeKey() != nullptr);

    // SHA-256 fingerprint format: 32 uppercase hex bytes separated by ':' -> 95 chars
    const std::string fp1 = cert.fingerprint();
    FLUX_CHECK(fp1.size() == 32 * 3 - 1);
    for (size_t i = 0; i < fp1.size(); ++i) {
        if ((i + 1) % 3 == 0) {
            FLUX_CHECK(fp1[i] == ':');
        } else {
            const unsigned char ch = static_cast<unsigned char>(fp1[i]);
            FLUX_CHECK(std::isdigit(ch) || (ch >= 'A' && ch <= 'F'));
        }
    }

    // Idempotent second generate() preserves existing certificate & fingerprint
    FLUX_CHECK(cert.generate() == Flux_Ok);
    FLUX_CHECK(cert.fingerprint() == fp1);

    cert.destroy();
    FLUX_CHECK(!cert.isValid());
    FLUX_CHECK(cert.fingerprint().empty());

    // GlobalCertificate ref-counted singleton
    auto* g1 = fluxrtc::ssl::GlobalCertificate::acquire();
    auto* g2 = fluxrtc::ssl::GlobalCertificate::acquire();
    FLUX_CHECK(g1 != nullptr && g1 == g2);
    FLUX_CHECK(g1->isValid());
    FLUX_CHECK(g1->fingerprint().size() == 95);
    fluxrtc::ssl::GlobalCertificate::release();
    fluxrtc::ssl::GlobalCertificate::release();
}

// ---------------------------------------------------------------------------
// 3. fluxrtc::SrtpSession standalone RTP/RTCP protect, unprotect, tamper & replay
// ---------------------------------------------------------------------------
void testSrtpSessionStandalone() {
    fluxrtc::ssl::initSrtp();

    // Uninitialized guards
    fluxrtc::SrtpSession uninit;
    FLUX_CHECK(!uninit.isInitialized());
    uint8_t dummy[64]{};
    int dummyLen = 24;
    FLUX_CHECK(uninit.protectRtp(dummy, &dummyLen) == ERROR_RTC_SRTP_PROTECT);
    FLUX_CHECK(uninit.protectRtcp(dummy, &dummyLen) == ERROR_RTC_SRTP_PROTECT);
    FLUX_CHECK(uninit.unprotectRtp(dummy, &dummyLen) == ERROR_RTC_SRTP_UNPROTECT);
    FLUX_CHECK(uninit.unprotectRtcp(dummy, &dummyLen) == ERROR_RTC_SRTP_UNPROTECT);

    // Symmetric 30-byte master keys (16B AES-128 key + 14B salt)
    std::array<uint8_t, 30> keyAtoB{};
    std::array<uint8_t, 30> keyBtoA{};
    for (size_t i = 0; i < 30; ++i) {
        keyAtoB[i] = static_cast<uint8_t>(0x10 + i);
        keyBtoA[i] = static_cast<uint8_t>(0xA0 + i);
    }

    fluxrtc::SrtpSession alice;
    fluxrtc::SrtpSession bob;
    FLUX_CHECK(alice.init(keyBtoA, keyAtoB) == Flux_Ok);
    FLUX_CHECK(bob.init(keyAtoB, keyBtoA) == Flux_Ok);
    FLUX_CHECK(alice.isInitialized() && bob.isInitialized());

    // Sequence of RTP packets Alice -> Bob
    std::vector<uint8_t> savedEncryptedPacket;
    for (uint16_t seq = 1000; seq < 1005; ++seq) {
        const std::string payload = "hello-srtp-frame-" + std::to_string(seq);
        const auto plain = makeRtpPacket(seq, 90000U + seq * 3000U, 0x12345678U, payload);

        std::vector<uint8_t> wire(plain.size() + 64, 0);
        std::memcpy(wire.data(), plain.data(), plain.size());
        int wireLen = static_cast<int>(plain.size());

        FLUX_CHECK(alice.protectRtp(wire.data(), &wireLen) == Flux_Ok);
        // AES_CM_128_HMAC_SHA1_80 adds 10-byte authentication tag
        FLUX_CHECK(wireLen == static_cast<int>(plain.size()) + 10);
        // Payload must actually be encrypted
        FLUX_CHECK(std::memcmp(wire.data() + 12, plain.data() + 12, payload.size()) != 0);

        if (seq == 1002) {
            savedEncryptedPacket.assign(wire.begin(), wire.begin() + wireLen);
        }

        // Tampered copy must be rejected by authentication tag verification
        std::vector<uint8_t> tampered(wire.begin(), wire.begin() + wireLen);
        tampered[14] ^= 0x01;
        int tamperedLen = wireLen;
        FLUX_CHECK(bob.unprotectRtp(tampered.data(), &tamperedLen) == ERROR_RTC_SRTP_UNPROTECT);

        // Authentic packet decrypts bit-exact
        int outLen = wireLen;
        FLUX_CHECK(bob.unprotectRtp(wire.data(), &outLen) == Flux_Ok);
        FLUX_CHECK(outLen == static_cast<int>(plain.size()));
        FLUX_CHECK(std::memcmp(wire.data(), plain.data(), plain.size()) == 0);
    }

    // Replaying an already accepted RTP packet must trigger anti-replay error
    {
        std::vector<uint8_t> replay = savedEncryptedPacket;
        int replayLen = static_cast<int>(replay.size());
        FLUX_CHECK(bob.unprotectRtp(replay.data(), &replayLen) == srtp_err_status_replay_fail);
    }

    // RTCP SR roundtrip Bob -> Alice + tamper rejection
    {
        const auto plainRtcp = makeRtcpSrPacket(0x87654321U, 42U, 42000U);
        std::vector<uint8_t> wire(plainRtcp.size() + 64, 0);
        std::memcpy(wire.data(), plainRtcp.data(), plainRtcp.size());
        int wireLen = static_cast<int>(plainRtcp.size());

        FLUX_CHECK(bob.protectRtcp(wire.data(), &wireLen) == Flux_Ok);
        // SRTCP adds 4-byte E/index + 10-byte HMAC-SHA1-80 tag = 14 bytes
        FLUX_CHECK(wireLen == static_cast<int>(plainRtcp.size()) + 14);

        std::vector<uint8_t> tampered(wire.begin(), wire.begin() + wireLen);
        tampered[wireLen - 1] ^= 0x80;
        int tamperedLen = wireLen;
        FLUX_CHECK(alice.unprotectRtcp(tampered.data(), &tamperedLen) == ERROR_RTC_SRTP_UNPROTECT);

        int outLen = wireLen;
        FLUX_CHECK(alice.unprotectRtcp(wire.data(), &outLen) == Flux_Ok);
        FLUX_CHECK(outLen == static_cast<int>(plainRtcp.size()));
        FLUX_CHECK(std::memcmp(wire.data(), plainRtcp.data(), plainRtcp.size()) == 0);
    }

    // Reset & re-init lifecycle
    alice.reset();
    FLUX_CHECK(!alice.isInitialized());
    FLUX_CHECK(alice.init(keyBtoA, keyAtoB) == Flux_Ok);
    FLUX_CHECK(alice.isInitialized());
}

// ---------------------------------------------------------------------------
// 4. Full in-process DTLS 1.2 Client <-> Server handshake, SRTP key export,
//    bidirectional SRTP/SRTCP traffic, and Close Notify alert callback
// ---------------------------------------------------------------------------
struct InMemoryWire {
    std::deque<std::vector<uint8_t>> packets;
};

struct AlertRecord {
    int count = 0;
    int32_t uid = -1;
    std::string type;
    std::string desc;
};

void testDtlsFullHandshakeAndSrtpLoopback() {
    fluxrtc::ssl::initSrtp();

    // Independent ECDSA certificates for client and server
    fluxrtc::ssl::Certificate clientCert;
    fluxrtc::ssl::Certificate serverCert;
    FLUX_CHECK(clientCert.generate() == Flux_Ok);
    FLUX_CHECK(serverCert.generate() == Flux_Ok);
    FLUX_CHECK(clientCert.fingerprint() != serverCert.fingerprint());

    InMemoryWire c2sWire;
    InMemoryWire s2cWire;

    FluxRtcSocket clientSock;
    FluxRtcSocket serverSock;
    auto makeWireHook = [](InMemoryWire& wire) {
        return [&wire](char* data, int32_t nb) -> int32_t {
            if (data == nullptr || nb <= 0) {
                return ERROR_RTC_SOCKET;
            }
            wire.packets.emplace_back(reinterpret_cast<const uint8_t*>(data),
                                      reinterpret_cast<const uint8_t*>(data) + nb);
            return Flux_Ok;
        };
    };
    clientSock.setWriteHook(makeWireHook(c2sWire));
    serverSock.setWriteHook(makeWireHook(s2cWire));

    fluxrtc::SrtpSession clientSrtp;
    fluxrtc::SrtpSession serverSrtp;

    AlertRecord clientAlert{};
    AlertRecord serverAlert{};
    auto makeAlertCb = [](AlertRecord& rec) {
        return FluxSslCallback{
            .sslAlert = [&rec](int32_t uid, std::string_view type, std::string_view desc) {
                ++rec.count;
                rec.uid = uid;
                rec.type.assign(type);
                rec.desc.assign(desc);
            },
        };
    };
    FluxSslCallback clientSslCb = makeAlertCb(clientAlert);
    FluxSslCallback serverSslCb = makeAlertCb(serverAlert);

    FluxRtcDtls clientDtls;
    FluxRtcDtls serverDtls;

    clientDtls.session.uid = 1;
    clientDtls.session.sock = &clientSock;
    clientDtls.session.srtp = &clientSrtp;
    clientDtls.session.cert = &clientCert;
    clientDtls.session.sslCallback = &clientSslCb;

    serverDtls.session.uid = 2;
    serverDtls.session.sock = &serverSock;
    serverDtls.session.srtp = &serverSrtp;
    serverDtls.session.cert = &serverCert;
    serverDtls.session.sslCallback = &serverSslCb;

    FLUX_CHECK(clientDtls.init(/*isControlled=*/0) == Flux_Ok);
    FLUX_CHECK(serverDtls.init(/*isControlled=*/1) == Flux_Ok);
    FLUX_CHECK(clientDtls.isInitialized() && serverDtls.isInitialized());

    // Drive handshake deterministically on the test thread without spawning ARQ threads
    serverDtls.session.isStart = fluxtrue;

    FLUX_CHECK(clientDtls.doHandshake() == Flux_Ok);
    FLUX_CHECK(!c2sWire.packets.empty());

    int rounds = 0;
    while ((!clientDtls.session.handshake_done || !serverDtls.session.handshake_done) && rounds < 32) {
        ++rounds;

        while (!c2sWire.packets.empty()) {
            auto pkt = std::move(c2sWire.packets.front());
            c2sWire.packets.pop_front();
            FLUX_CHECK(serverDtls.processData(nullptr,
                                              reinterpret_cast<char*>(pkt.data()),
                                              static_cast<int32_t>(pkt.size())) == Flux_Ok);
        }
        if (!serverDtls.session.handshake_done) {
            FLUX_CHECK(serverDtls.doHandshake() == Flux_Ok);
        }

        while (!s2cWire.packets.empty()) {
            auto pkt = std::move(s2cWire.packets.front());
            s2cWire.packets.pop_front();
            FLUX_CHECK(clientDtls.processData(nullptr,
                                              reinterpret_cast<char*>(pkt.data()),
                                              static_cast<int32_t>(pkt.size())) == Flux_Ok);
        }
        if (!clientDtls.session.handshake_done) {
            FLUX_CHECK(clientDtls.doHandshake() == Flux_Ok);
        }
    }

    FLUX_CHECK(clientDtls.session.handshake_done == fluxtrue);
    FLUX_CHECK(serverDtls.session.handshake_done == fluxtrue);
    FLUX_CHECK(clientDtls.session.state == FluxDtlsStateClientDone);
    FLUX_CHECK(serverDtls.session.state == FluxDtlsStateClientDone);
    FLUX_CHECK(clientSrtp.isInitialized());
    FLUX_CHECK(serverSrtp.isInitialized());

    // Verify exported SRTP keying material symmetry:
    // client.send == server.recv && client.recv == server.send
    char cRecv[50]{}, cSend[50]{}, sRecv[50]{}, sSend[50]{};
    int cRecvLen = 0, cSendLen = 0, sRecvLen = 0, sSendLen = 0;
    FLUX_CHECK(clientDtls.getSrtpKey(cRecv, &cRecvLen, cSend, &cSendLen) == Flux_Ok);
    FLUX_CHECK(serverDtls.getSrtpKey(sRecv, &sRecvLen, sSend, &sSendLen) == Flux_Ok);
    FLUX_CHECK(cRecvLen == 30 && cSendLen == 30 && sRecvLen == 30 && sSendLen == 30);
    FLUX_CHECK(std::memcmp(cSend, sRecv, 30) == 0);
    FLUX_CHECK(std::memcmp(cRecv, sSend, 30) == 0);
    FLUX_CHECK(std::memcmp(cSend, cRecv, 30) != 0);

    // Ensure keys are non-trivial (not all zeros)
    const bool nonZeroSend = std::any_of(cSend, cSend + 30, [](char b) { return b != 0; });
    const bool nonZeroRecv = std::any_of(cRecv, cRecv + 30, [](char b) { return b != 0; });
    FLUX_CHECK(nonZeroSend && nonZeroRecv);

    // Verify bidirectional RTP & RTCP protection using the DTLS-derived SrtpSessions
    {
        const auto plainRtp = makeRtpPacket(7, 180000U, 0xCAFEBABEU, "dtls-derived-client-to-server");
        std::vector<uint8_t> buf(plainRtp.size() + 64, 0);
        std::memcpy(buf.data(), plainRtp.data(), plainRtp.size());
        int len = static_cast<int>(plainRtp.size());

        FLUX_CHECK(clientSrtp.protectRtp(buf.data(), &len) == Flux_Ok);
        FLUX_CHECK(serverSrtp.unprotectRtp(buf.data(), &len) == Flux_Ok);
        FLUX_CHECK(len == static_cast<int>(plainRtp.size()));
        FLUX_CHECK(std::memcmp(buf.data(), plainRtp.data(), plainRtp.size()) == 0);
    }
    {
        const auto plainRtp = makeRtpPacket(19, 270000U, 0xDEADBEEFU, "dtls-derived-server-to-client");
        std::vector<uint8_t> buf(plainRtp.size() + 64, 0);
        std::memcpy(buf.data(), plainRtp.data(), plainRtp.size());
        int len = static_cast<int>(plainRtp.size());

        FLUX_CHECK(serverSrtp.protectRtp(buf.data(), &len) == Flux_Ok);
        FLUX_CHECK(clientSrtp.unprotectRtp(buf.data(), &len) == Flux_Ok);
        FLUX_CHECK(len == static_cast<int>(plainRtp.size()));
        FLUX_CHECK(std::memcmp(buf.data(), plainRtp.data(), plainRtp.size()) == 0);
    }
    {
        const auto plainRtcp = makeRtcpSrPacket(0xCAFEBABEU, 100U, 120000U);
        std::vector<uint8_t> buf(plainRtcp.size() + 64, 0);
        std::memcpy(buf.data(), plainRtcp.data(), plainRtcp.size());
        int len = static_cast<int>(plainRtcp.size());

        FLUX_CHECK(clientSrtp.protectRtcp(buf.data(), &len) == Flux_Ok);
        FLUX_CHECK(serverSrtp.unprotectRtcp(buf.data(), &len) == Flux_Ok);
        FLUX_CHECK(len == static_cast<int>(plainRtcp.size()));
        FLUX_CHECK(std::memcmp(buf.data(), plainRtcp.data(), plainRtcp.size()) == 0);
    }

    // Client sends DTLS Close Notify -> Server receives alert & fires sslAlert callback
    c2sWire.packets.clear();
    clientDtls.session.isSendAlert = fluxtrue;
    FLUX_CHECK(clientDtls.sendDtlsAlert() == Flux_Ok);
    FLUX_CHECK(!c2sWire.packets.empty());

    while (!c2sWire.packets.empty()) {
        auto pkt = std::move(c2sWire.packets.front());
        c2sWire.packets.pop_front();
        FLUX_CHECK(serverDtls.processData(nullptr,
                                          reinterpret_cast<char*>(pkt.data()),
                                          static_cast<int32_t>(pkt.size())) == Flux_Ok);
    }
    FLUX_CHECK(serverDtls.session.isRecvAlert == fluxtrue);
    FLUX_CHECK(serverAlert.count == 1);
    FLUX_CHECK(serverAlert.uid == 2);
    FLUX_CHECK(serverAlert.type == "warning");
    FLUX_CHECK(serverAlert.desc == "CN");

    clientDtls.destroy();
    serverDtls.destroy();
    FLUX_CHECK(!clientDtls.isInitialized() && !serverDtls.isInitialized());
}

// ---------------------------------------------------------------------------
// 5. DTLS uninitialized guards & filterData handshake state transitions
// ---------------------------------------------------------------------------
void testDtlsFilterAndUninitializedGuards() {
    FluxRtcDtls dtls;
    FLUX_CHECK(!dtls.isInitialized());

    char dummy[32]{};
    int klen = 0;
    FLUX_CHECK(dtls.doHandshake() == ERROR_RTC_DTLS);
    FLUX_CHECK(dtls.startHandShake() == ERROR_RTC_DTLS);
    FLUX_CHECK(dtls.processData(nullptr, dummy, sizeof(dummy)) == ERROR_RTC_DTLS);
    FLUX_CHECK(dtls.filterData(reinterpret_cast<uint8_t*>(dummy), sizeof(dummy)) == ERROR_RTC_DTLS);
    FLUX_CHECK(dtls.getSrtpKey(dummy, &klen, dummy, &klen) == ERROR_RTC_DTLS);
    FLUX_CHECK(dtls.sendSctpData(reinterpret_cast<uint8_t*>(dummy), sizeof(dummy)) == ERROR_RTC_DTLS);
    FLUX_CHECK(dtls.sendDtlsAlert() == Flux_Ok);

    // Initialize and exercise filterData transitions
    fluxrtc::ssl::Certificate cert;
    FLUX_CHECK(cert.generate() == Flux_Ok);
    dtls.session.cert = &cert;
    FLUX_CHECK(dtls.init(/*isControlled=*/0) == Flux_Ok);
    FLUX_CHECK(dtls.session.state == FluxDtlsStateInit);

    uint8_t clientHelloRecord[16]{};
    clientHelloRecord[0] = 22;   // Handshake content type
    clientHelloRecord[13] = 1;   // ClientHello
    FLUX_CHECK(dtls.filterData(clientHelloRecord, sizeof(clientHelloRecord)) == Flux_Ok);
    FLUX_CHECK(dtls.session.state == FluxDtlsStateClientHello);
    FLUX_CHECK(dtls.session.reset_timer_ == fluxfalse);

    uint8_t certRecord[16]{};
    certRecord[0] = 22;   // Handshake content type
    certRecord[13] = 11;  // Certificate
    FLUX_CHECK(dtls.filterData(certRecord, sizeof(certRecord)) == Flux_Ok);
    FLUX_CHECK(dtls.session.state == FluxDtlsStateClientCertificate);
    FLUX_CHECK(dtls.session.reset_timer_ == fluxtrue);

    dtls.destroy();
}

}  // namespace

int main() {
    testSslCryptoPrimitives();
    testCertificateAndGlobalPool();
    testSrtpSessionStandalone();
    testDtlsFullHandshakeAndSrtpLoopback();
    testDtlsFilterAndUninitializedGuards();

    std::cout << "[PASS] test_dtls_srtp (all 5 test suites passed)\n";
    return 0;
}
