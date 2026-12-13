//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
// Unit tests for FluxRTC signaling layer: WHIP/WHEP, SRS, and ZLMediaKit.
// Exercises the real FluxWhip.cpp, FluxSrsConnection.cpp, and FluxZlmConnection.cpp
// against an in-process mock HTTP transport (zero external network or port binds).
//
#include <internal/rtc/FluxPeerConnection.h>
#include <internal/rtc/FluxWhip.h>
#include <internal/util/sys/FluxHttp.h>

#include <nlohmann/json.hpp>

#include <cstdlib>
#include <cstring>
#include <iostream>
#include <string>
#include <string_view>

#define FLUX_CHECK(cond)                                                                 \
    do {                                                                                 \
        if (!(cond)) {                                                                   \
            std::cerr << "[FAIL] " << __FILE__ << ":" << __LINE__ << ": " #cond << "\n"; \
            std::abort();                                                                \
        }                                                                                \
    } while (0)

namespace {

struct MockState {
    // PeerConnection mock controls
    bool connected = false;
    int32_t createOfferRet = Flux_Ok;
    std::string offerSdp = "v=0\r\no=- 1 2 IN IP4 0.0.0.0\r\ns=-\r\nt=0 0\r\n";
    std::string capturedLocalSdp;
    std::string capturedRemoteSdp;
    int createOfferCalls = 0;

    // HTTP mock controls
    int httpCalls = 0;
    bool lastIsWhip = false;
    FluxIpFamilyType lastFamily = Flux_IpFamilyType_IPV4;
    std::string lastHost;
    int32_t lastPort = 0;
    std::string lastApiPath;
    std::string lastBody;
    int32_t httpRet = Flux_Ok;
    std::string httpResponse;

    void reset() { *this = MockState{}; }
};

MockState g_mock;

} // namespace

// ---------------------------------------------------------------------------
// Link-time mock implementations of FluxPeerConnection & fluxrtc::http::post
// ---------------------------------------------------------------------------
FluxPeerConnection::~FluxPeerConnection() = default;

fluxbool FluxPeerConnection::isConnected(const FluxPeer* /*peer*/) {
    return g_mock.connected ? fluxtrue : fluxfalse;
}

int32_t FluxPeerConnection::createOffer(FluxPeer* /*peer*/, char** psdp) {
    ++g_mock.createOfferCalls;
    if (g_mock.createOfferRet != Flux_Ok) {
        *psdp = nullptr;
        return g_mock.createOfferRet;
    }
    auto* buf = static_cast<char*>(std::malloc(g_mock.offerSdp.size() + 1));
    std::memcpy(buf, g_mock.offerSdp.data(), g_mock.offerSdp.size() + 1);
    *psdp = buf;
    return Flux_Ok;
}

int32_t FluxPeerConnection::setLocalDescription(FluxPeer* /*peer*/, char* sdp) {
    g_mock.capturedLocalSdp = sdp ? sdp : "";
    return Flux_Ok;
}

int32_t FluxPeerConnection::setRemoteDescription(FluxPeer* /*peer*/, char* sdp) {
    g_mock.capturedRemoteSdp = sdp ? sdp : "";
    return Flux_Ok;
}

namespace fluxrtc::http {

int32_t post(const PostOptions& options, std::string& outRawResponse) {
    ++g_mock.httpCalls;
    g_mock.lastIsWhip = options.isWhip;
    g_mock.lastFamily = options.family;
    g_mock.lastHost = std::string(options.host);
    g_mock.lastPort = options.port;
    g_mock.lastApiPath = std::string(options.apiPath);
    g_mock.lastBody = std::string(options.body);
    outRawResponse = g_mock.httpResponse;
    return g_mock.httpRet;
}

} // namespace fluxrtc::http

namespace {

FluxPeer makePeer(FluxRtcDirection dir) {
    FluxPeer peer{};
    peer.peerInfo.familyType = Flux_IpFamilyType_IPV4;
    peer.peerInfo.direction = dir;
    return peer;
}

// ---------------------------------------------------------------------------
// 1. WHIP / WHEP Signaling
// ---------------------------------------------------------------------------
void testWhipSignaling() {
    // Null peer & already-connected short-circuit
    FLUX_CHECK(fluxrtc::whip::connectWhipWhep(nullptr, "http://127.0.0.1:8080/whip") == ERROR_RTC_PEERCONNECTION);

    g_mock.reset();
    g_mock.connected = true;
    FluxPeer peer = makePeer(FluxSendonly);
    FLUX_CHECK(fluxrtc::whip::connectWhipWhep(&peer, "http://127.0.0.1:8080/whip") == Flux_Ok);
    FLUX_CHECK(g_mock.httpCalls == 0 && g_mock.createOfferCalls == 0);

    // Success: 201 Created with SDP + trailing blank line
    g_mock.reset();
    g_mock.httpResponse =
        "HTTP/1.1 201 Created\r\n"
        "Content-Type: application/sdp\r\n\r\n"
        "v=0\r\n"
        "o=whip 1 2 IN IP4 127.0.0.1\r\n"
        "s=WHIP\r\n\r\n"
        "ignored-trailing";
    FLUX_CHECK(fluxrtc::whip::connectWhipWhep(&peer, "http://10.0.0.5:1985/rtc/v1/whip/?app=live&stream=s1") == Flux_Ok);
    FLUX_CHECK(g_mock.httpCalls == 1);
    FLUX_CHECK(g_mock.lastIsWhip);
    FLUX_CHECK(g_mock.lastHost == "10.0.0.5");
    FLUX_CHECK(g_mock.lastPort == 1985);
    FLUX_CHECK(g_mock.lastApiPath == "rtc/v1/whip/?app=live&stream=s1");
    FLUX_CHECK(g_mock.lastBody == g_mock.offerSdp);
    FLUX_CHECK(g_mock.capturedLocalSdp == g_mock.offerSdp);
    FLUX_CHECK(g_mock.capturedRemoteSdp == "v=0\no=whip 1 2 IN IP4 127.0.0.1\ns=WHIP");
    FLUX_CHECK(peer.peerInfo.iceMode == FluxIceModeLite);

    // Non-201 HTTP response -> ERROR_RTC_Whip
    g_mock.reset();
    g_mock.httpResponse = "HTTP/1.1 200 OK\r\n\r\nv=0\r\n";
    FLUX_CHECK(fluxrtc::whip::connectWhipWhep(&peer, "http://10.0.0.5:1985/whip") == ERROR_RTC_Whip);

    // 201 Created without v=0 SDP -> ERROR_RTC_Whip
    g_mock.reset();
    g_mock.httpResponse = "HTTP/1.1 201 Created\r\n\r\nnot-an-sdp";
    FLUX_CHECK(fluxrtc::whip::connectWhipWhep(&peer, "http://10.0.0.5:1985/whip") == ERROR_RTC_Whip);

    // HTTP transport failure
    g_mock.reset();
    g_mock.httpRet = 1;
    g_mock.httpResponse = "HTTP/1.1 500 Internal Server Error\r\n\r\nfail";
    FLUX_CHECK(fluxrtc::whip::connectWhipWhep(&peer, "http://10.0.0.5:1985/whip") != Flux_Ok);

    // createOffer failure aborts before HTTP
    g_mock.reset();
    g_mock.createOfferRet = ERROR_RTC_SDP_DECODE;
    FLUX_CHECK(fluxrtc::whip::connectWhipWhep(&peer, "http://10.0.0.5:1985/whip") == ERROR_RTC_SDP_DECODE);
    FLUX_CHECK(g_mock.httpCalls == 0);

    std::cout << "[PASS] testWhipSignaling\n";
}

// ---------------------------------------------------------------------------
// 2. SRS Signaling (publish & play JSON exchange + error handling)
// ---------------------------------------------------------------------------
void testSrsSignaling() {
    // Publish
    g_mock.reset();
    g_mock.httpResponse =
        "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\n\r\n"
        R"({"code":0,"server":"vid-1","sessionid":"sess-9","sdp":"v=0\r\ns=SRS-Pub\r\n"})";

    FluxPeer pubPeer = makePeer(FluxSendonly);
    FLUX_CHECK(fluxrtc::whip::connectSfu(&pubPeer, "webrtc://192.168.1.10:1985/live/cam1", Flux_Server_Srs) == Flux_Ok);
    FLUX_CHECK(!g_mock.lastIsWhip);
    FLUX_CHECK(g_mock.lastHost == "192.168.1.10" && g_mock.lastPort == 1985);
    FLUX_CHECK(g_mock.lastApiPath == "rtc/v1/publish/");

    const auto reqJson = nlohmann::json::parse(g_mock.lastBody, nullptr, false);
    FLUX_CHECK(!reqJson.is_discarded() && reqJson.is_object());
    FLUX_CHECK(reqJson.at("streamurl") == "webrtc://192.168.1.10:1985/live/cam1");
    FLUX_CHECK(reqJson.at("clientip").is_null());
    FLUX_CHECK(reqJson.at("sdp") == g_mock.offerSdp);
    FLUX_CHECK(g_mock.capturedRemoteSdp == "v=0\ns=SRS-Pub\n");

    // Play
    g_mock.reset();
    g_mock.httpResponse =
        "HTTP/1.1 200 OK\r\n\r\n"
        R"({"code":0,"sdp":"v=0\r\ns=SRS-Play\r\n"})";
    FluxPeer playPeer = makePeer(FluxRecvonly);
    FLUX_CHECK(fluxrtc::whip::connectSfu(&playPeer, "webrtc://192.168.1.10:1985/live/cam1", Flux_Server_Srs) == Flux_Ok);
    FLUX_CHECK(g_mock.lastApiPath == "rtc/v1/play/");
    FLUX_CHECK(g_mock.capturedRemoteSdp == "v=0\ns=SRS-Play\n");

    // Non-zero SRS error code -> ERROR_SERVER_ConnectFailure
    g_mock.reset();
    g_mock.httpResponse = "HTTP/1.1 200 OK\r\n\r\n{\"code\":400,\"msg\":\"bad\"}";
    FLUX_CHECK(fluxrtc::whip::connectSfu(&playPeer, "webrtc://192.168.1.10:1985/live/cam1", Flux_Server_Srs) ==
               ERROR_SERVER_ConnectFailure);

    // Malformed JSON -> ERROR_STRING
    g_mock.reset();
    g_mock.httpResponse = "HTTP/1.1 200 OK\r\n\r\n{not-valid-json";
    FLUX_CHECK(fluxrtc::whip::connectSfu(&playPeer, "webrtc://192.168.1.10:1985/live/cam1", Flux_Server_Srs) ==
               ERROR_STRING);

    std::cout << "[PASS] testSrsSignaling\n";
}

// ---------------------------------------------------------------------------
// 3. ZLMediaKit Signaling (push & play + error handling + unknown server)
// ---------------------------------------------------------------------------
void testZlmSignaling() {
    // Push
    g_mock.reset();
    g_mock.httpResponse =
        "HTTP/1.1 200 OK\r\n\r\n"
        R"({"code":0,"id":"zlm-1","sdp":"v=0\r\ns=ZLM-Push\r\n"})";

    FluxPeer pushPeer = makePeer(FluxSendonly);
    FLUX_CHECK(fluxrtc::whip::connectSfu(&pushPeer, "webrtc://10.1.2.3:8080/live/streamA", Flux_Server_Zlm) == Flux_Ok);
    FLUX_CHECK(g_mock.lastHost == "10.1.2.3" && g_mock.lastPort == 8080);
    FLUX_CHECK(g_mock.lastApiPath == "index/api/webrtc?app=live&stream=streamA&type=push");
    // ZLM converts local SDP CRLF -> LF before posting
    FLUX_CHECK(g_mock.lastBody.find("\r\n") == std::string::npos);
    FLUX_CHECK(g_mock.capturedRemoteSdp == "v=0\ns=ZLM-Push\n");

    // Play
    g_mock.reset();
    g_mock.httpResponse =
        "HTTP/1.1 200 OK\r\n\r\n"
        R"({"code":0,"id":"zlm-2","sdp":"v=0\r\ns=ZLM-Play\r\n"})";
    FluxPeer playPeer = makePeer(FluxRecvonly);
    FLUX_CHECK(fluxrtc::whip::connectSfu(&playPeer, "webrtc://10.1.2.3:8080/live/streamA", Flux_Server_Zlm) == Flux_Ok);
    FLUX_CHECK(g_mock.lastApiPath == "index/api/webrtc?app=live&stream=streamA&type=play");
    FLUX_CHECK(g_mock.capturedRemoteSdp == "v=0\ns=ZLM-Play\n");

    // Error code -> ERROR_SERVER_ConnectFailure
    g_mock.reset();
    g_mock.httpResponse = "HTTP/1.1 200 OK\r\n\r\n{\"code\":-1}";
    FLUX_CHECK(fluxrtc::whip::connectSfu(&playPeer, "webrtc://10.1.2.3:8080/live/streamA", Flux_Server_Zlm) ==
               ERROR_SERVER_ConnectFailure);

    // Missing JSON object -> ERROR_STRING
    g_mock.reset();
    g_mock.httpResponse = "HTTP/1.1 200 OK\r\n\r\nplain text body";
    FLUX_CHECK(fluxrtc::whip::connectSfu(&playPeer, "webrtc://10.1.2.3:8080/live/streamA", Flux_Server_Zlm) ==
               ERROR_STRING);

    // Unknown server type -> ERROR_RTC_PEERCONNECTION
    FLUX_CHECK(fluxrtc::whip::connectSfu(&playPeer, "webrtc://10.1.2.3:8080/live/streamA", 999) ==
               ERROR_RTC_PEERCONNECTION);

    std::cout << "[PASS] testZlmSignaling\n";
}

} // namespace

int main() {
    testWhipSignaling();
    testSrsSignaling();
    testZlmSignaling();
    std::cout << "ALL SIGNALING TESTS PASSED\n";
    return 0;
}
