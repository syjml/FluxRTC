//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
// Unit tests for FluxRTC SDP parsing, encoding, candidate JSON, and session negotiation.
//
#include <internal/rtc/FluxPeerInfo.h>
#include <internal/util/buffer/FluxBuffer.h>
#include <rtc/FluxRtcSession.h>
#include <sdp/FluxCandidate.h>
#include <sdp/FluxMediaDesc.h>
#include <sdp/FluxMediaPayloadType.h>
#include <sdp/FluxRtcSdp.h>
#include <sdp/FluxSSRCInfo.h>
#include <sdp/FluxSdp.h>

#include <nlohmann/json.hpp>

#include <array>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <string>

#define FLUX_CHECK(cond)                                                                 \
    do {                                                                                 \
        if (!(cond)) {                                                                   \
            std::cerr << "[FAIL] " << __FILE__ << ":" << __LINE__ << ": " #cond << "\n"; \
            std::abort();                                                                \
        }                                                                                \
    } while (0)

namespace {

// ---------------------------------------------------------------------------
// 1. FluxCandidate parse / toBuffer / toString / toJson
// ---------------------------------------------------------------------------
void testCandidateCodec() {
    FluxCandidate host{};
    FLUX_CHECK(host.parse("1 1 udp 2122260223 192.168.1.50 54321 typ host generation 0",
                          Flux_IpFamilyType_IPV4) == Flux_Ok);
    FLUX_CHECK(host.candidateType == FluxIceHost);
    FLUX_CHECK(host.socketProtocol == Flux_Socket_Protocol_Udp);
    FLUX_CHECK(host.address.ipString() == "192.168.1.50");
    FLUX_CHECK(host.address.port() == 54321);

    const std::string line = host.toString(2);
    FLUX_CHECK(line.starts_with("a=candidate:2 1 udp "));
    FLUX_CHECK(line.find("192.168.1.50 54321 typ host generation 0\r\n") != std::string::npos);

    // Re-parse encoded candidate line (stripping "a=candidate:" and trailing CRLF)
    FluxCandidate reparsed{};
    const std::string body = line.substr(12, line.size() - 14);
    FLUX_CHECK(reparsed.parse(body, Flux_IpFamilyType_IPV4) == Flux_Ok);
    FLUX_CHECK(reparsed.candidateType == FluxIceHost);
    FLUX_CHECK(reparsed.address.ipString() == "192.168.1.50");
    FLUX_CHECK(reparsed.address.port() == 54321);

    // SRFLX TCP + JSON serialization validated via nlohmann::json
    FluxCandidate srflx{};
    FLUX_CHECK(srflx.parse("3 1 tcp 1686052607 203.0.113.9 40000 typ srflx raddr 10.0.0.2 rport 40000",
                           Flux_IpFamilyType_IPV4) == Flux_Ok);
    FLUX_CHECK(srflx.candidateType == FluxIceServerReflexive);
    FLUX_CHECK(srflx.socketProtocol == Flux_Socket_Protocol_Tcp);

    const std::string jsonStr = srflx.toJson(3, "ufrag123", " raddr 10.0.0.2 rport 40000");
    const auto j = nlohmann::json::parse(jsonStr, nullptr, false);
    FLUX_CHECK(!j.is_discarded() && j.is_object());
    FLUX_CHECK(j.at("sdpMid") == "0");
    FLUX_CHECK(j.at("sdpMLineIndex") == 3);
    FLUX_CHECK(j.at("usernameFragment") == "ufrag123");
    const std::string candField = j.at("candidate").get<std::string>();
    FLUX_CHECK(candField.find("203.0.113.9 40000 typ srflx raddr 10.0.0.2 rport 40000") != std::string::npos);
    FLUX_CHECK(candField.find("ufrag ufrag123") != std::string::npos);

    // Relay candidate
    FluxCandidate relay{};
    FLUX_CHECK(relay.parse("4 1 udp 16777215 198.51.100.7 3478 typ relay", Flux_IpFamilyType_IPV4) == Flux_Ok);
    FLUX_CHECK(relay.candidateType == FluxIceRelayed);

    // Malformed candidate rejected
    FluxCandidate bad{};
    FLUX_CHECK(bad.parse("too short", Flux_IpFamilyType_IPV4) != Flux_Ok);

    std::cout << "[PASS] testCandidateCodec\n";
}

// ---------------------------------------------------------------------------
// 2. FluxMediaPayloadType, FluxSSRCInfo, FluxSSRCGroup (including unsigned >2^31 SSRC)
// ---------------------------------------------------------------------------
void testPayloadAndSsrcEncoding() {
    FluxMediaPayloadType pt;
    pt.payload_type = 96;
    pt.encoding_name = "H264";
    pt.clock_rate = 90000;
    pt.format_specific_param = "level-asymmetry-allowed=1;packetization-mode=1;profile-level-id=42e01f";
    pt.rtcp_fb = {"transport-cc", "nack", "nack pli"};

    std::array<char, 512> buf{};
    fluxrtc::ByteBuffer os(buf.data(), static_cast<int32_t>(buf.size()));
    FLUX_CHECK(pt.encode(os) == Flux_Ok);
    const std::string ptText(os.data(), static_cast<size_t>(os.pos()));
    FLUX_CHECK(ptText.find("a=rtpmap:96 H264/90000\r\n") != std::string::npos);
    FLUX_CHECK(ptText.find("a=rtcp-fb:96 transport-cc\r\n") != std::string::npos);
    FLUX_CHECK(ptText.find("a=rtcp-fb:96 nack pli\r\n") != std::string::npos);
    FLUX_CHECK(ptText.find("a=fmtp:96 level-asymmetry-allowed=1;packetization-mode=1;profile-level-id=42e01f\r\n") != std::string::npos);

    // SSRC info with unsigned SSRC > 2^31
    FluxSSRCInfo ssrcInfo;
    ssrcInfo.ssrc = 3500000000u;
    ssrcInfo.cname = "FluxRTC";
    ssrcInfo.msid = "stream0";
    ssrcInfo.msid_tracker = "track0";
    ssrcInfo.mslabel = "stream0";
    ssrcInfo.label = "track0";

    os.reset(buf.data(), static_cast<int32_t>(buf.size()));
    FLUX_CHECK(ssrcInfo.encode(os) == Flux_Ok);
    const std::string ssrcText(os.data(), static_cast<size_t>(os.pos()));
    FLUX_CHECK(ssrcText.find("a=ssrc:3500000000 cname:FluxRTC\r\n") != std::string::npos);
    FLUX_CHECK(ssrcText.find("a=ssrc:3500000000 msid:stream0 track0\r\n") != std::string::npos);

    // Invalid ssrc==0 fails
    FluxSSRCInfo zeroSsrc;
    FLUX_CHECK(zeroSsrc.encode(os) != Flux_Ok);

    // SSRC group with unsigned SSRCs > 2^31 must not emit negative numbers
    FluxSSRCGroup grp;
    grp.semantic = "FID";
    grp.groups = {3500000000u, 3600000000u};
    os.reset(buf.data(), static_cast<int32_t>(buf.size()));
    FLUX_CHECK(grp.encode(os) == Flux_Ok);
    const std::string grpText(os.data(), static_cast<size_t>(os.pos()));
    FLUX_CHECK(grpText == "a=ssrc-group:FID 3500000000 3600000000");

    std::cout << "[PASS] testPayloadAndSsrcEncoding\n";
}

// ---------------------------------------------------------------------------
// 3. FluxSdp Parse & Encode Roundtrip + Edge Cases (long fmtp, malformed ssrc, CRLF/LF)
// ---------------------------------------------------------------------------
void testSdpParseEncodeRoundtrip() {
    const std::string longFmtp(200, 'x'); // > 128 bytes to verify no stack buffer overflow
    const std::string sampleSdp =
        "v=0\r\n"
        "o=FluxRTC 987654321 2 IN IP4 0.0.0.0\r\n"
        "s=FluxRTCSession\r\n"
        "t=0 0\r\n"
        "a=ice-lite\r\n"
        "a=group:BUNDLE 0 1\r\n"
        "a=msid-semantic: WMS FluxStream\r\n"
        "m=audio 9 UDP/TLS/RTP/SAVPF 111\r\n"
        "c=IN IP4 0.0.0.0\r\n"
        "a=ice-ufrag:ufragA\r\n"
        "a=ice-pwd:passwordSecret0123456789\r\n"
        "a=fingerprint:sha-256 AA:BB:CC:DD\r\n"
        "a=setup:active\r\n"
        "a=mid:0\r\n"
        "a=msid:FluxStream audioTrack0\r\n"
        "a=sendonly\r\n"
        "a=rtcp-mux\r\n"
        "a=rtpmap:111 opus/48000/2\r\n"
        "a=fmtp:111 minptime=10;useinbandfec=1\r\n"
        "a=ssrc:10001 cname:FluxRTC\r\n"
        "a=ssrc:10001 malformedNoColon\r\n"
        "m=video 9 UDP/TLS/RTP/SAVPF 102 106\r\n"
        "c=IN IP4 0.0.0.0\r\n"
        "a=ice-ufrag:ufragA\r\n"
        "a=ice-pwd:passwordSecret0123456789\r\n"
        "a=fingerprint:sha-256 AA:BB:CC:DD\r\n"
        "a=setup:active\r\n"
        "a=mid:1\r\n"
        "a=extmap:5 http://www.ietf.org/id/draft-holmer-rmcat-transport-wide-cc-extensions-01\r\n"
        "a=sendonly\r\n"
        "a=rtcp-mux\r\n"
        "a=rtpmap:102 H264/90000\r\n"
        "a=rtcp-fb:102 transport-cc\r\n"
        "a=rtcp-fb:102 nack\r\n"
        "a=fmtp:102 " + longFmtp + "\r\n"
        "a=rtpmap:106 H265/90000\r\n"
        "a=fmtp:106 profile-id=1\r\n"
        "a=ssrc:20001 cname:FluxRTC\r\n"
        "a=ssrc:20002 cname:FluxRTC\r\n"
        "a=ssrc-group:FID 20001 20002\r\n"
        "a=candidate:0 1 udp 2122260223 127.0.0.1 16000 typ host generation 0\r\n";

    FluxSdp parsed;
    FLUX_CHECK(parsed.parse(sampleSdp) == Flux_Ok);
    FLUX_CHECK(parsed.iceMode == FluxIceModeLite);
    FLUX_CHECK(parsed.username == "FluxRTC");
    FLUX_CHECK(parsed.session_id == "987654321");
    FLUX_CHECK(parsed.group_policy == "BUNDLE");
    FLUX_CHECK(parsed.groups.size() == 2 && parsed.groups[0] == "0" && parsed.groups[1] == "1");
    FLUX_CHECK(parsed.media_descs.size() == 2);

    FluxMediaDesc* audio = parsed.findMediaDesc("audio");
    FluxMediaDesc* video = parsed.findMediaDesc("video");
    FLUX_CHECK(audio != nullptr && video != nullptr);
    FLUX_CHECK(audio->hasEncodingName("OPUS"));
    FLUX_CHECK(audio->ssrc_infos.size() == 1 && audio->ssrc_infos[0].ssrc == 10001u);
    FLUX_CHECK(audio->ssrc_infos[0].msid == "FluxStream"); // inherited from media_desc.msid

    FLUX_CHECK(video->hasEncodingName("h264") && video->hasEncodingName("H265"));
    FLUX_CHECK(video->findPayloadType(102)->format_specific_param == longFmtp);
    FLUX_CHECK(video->extmaps.size() == 1 && video->extmaps[0].mapid == 5);
    FLUX_CHECK(video->ssrc_groups.size() == 1 && video->ssrc_groups[0].semantic == "FID");
    FLUX_CHECK(video->candidates.size() == 1 && video->candidates[0].address.port() == 16000);

    // Encode -> re-parse roundtrip
    std::array<char, 8192> encBuf{};
    fluxrtc::ByteBuffer os(encBuf.data(), static_cast<int32_t>(encBuf.size()));
    FLUX_CHECK(parsed.encode(os) == Flux_Ok);
    const std::string encoded(os.data(), static_cast<size_t>(os.pos()));

    FluxSdp reparsed;
    FLUX_CHECK(reparsed.parse(encoded) == Flux_Ok);
    FLUX_CHECK(reparsed.iceMode == FluxIceModeLite);
    FLUX_CHECK(reparsed.media_descs.size() == 2);
    FLUX_CHECK(reparsed.findMediaDesc("video")->findPayloadType(102)->format_specific_param == longFmtp);

    // Error handling: invalid line without '='
    FluxSdp badSdp;
    FLUX_CHECK(badSdp.parse("not-a-valid-sdp-line\n") != Flux_Ok);

    // Duplicate extmap id rejected
    FluxMediaDesc dupExt;
    FLUX_CHECK(dupExt.parseLine("a=extmap:3 urn:ext:a") == Flux_Ok);
    FLUX_CHECK(dupExt.parseLine("a=extmap:3 urn:ext:b") != Flux_Ok);

    std::cout << "[PASS] testSdpParseEncodeRoundtrip\n";
}

// ---------------------------------------------------------------------------
// 4. fluxrtc::sdp::genLocalSdp + parseRemoteSdp end-to-end session negotiation
// ---------------------------------------------------------------------------
void testSessionOfferAnswerNegotiation() {
    FluxPeerInfo pubInfo{};
    fluxrtc::initPeerInfo(pubInfo);
    pubInfo.direction = FluxSendonly;
    pubInfo.pushVideo.videoEncoderType = Flux_VED_H265;
    pubInfo.rtc.enableSdpCandidate = fluxfalse;

    FluxPeerCallback cb{};
    FluxRtcSession pubSession;
    pubSession.context.peerInfo = &pubInfo;
    pubSession.context.peerCallback = &cb;
    pubSession.context.init();
    pubSession.context.enableAudioTrack = fluxtrue;
    pubSession.context.enableVideoTrack = fluxtrue;
    pubSession.context.audioDirection = FluxSendonly;
    pubSession.context.videoDirection = FluxSendonly;
    pubSession.context.h265PayloadType = 109;
    pubSession.context.twccId = 6;
    pubSession.enableDatachannel = fluxtrue;

    char* offerRaw = nullptr;
    FLUX_CHECK(fluxrtc::sdp::genLocalSdp(&pubSession, 16000, &offerRaw,
                                         FluxSendonly, FluxSendonly, FluxIceModeFull) == Flux_Ok);
    FLUX_CHECK(offerRaw != nullptr);
    const std::string offerStr(offerRaw);
    std::free(offerRaw);

    FLUX_CHECK(offerStr.find("o=FluxRTC ") != std::string::npos);
    FLUX_CHECK(offerStr.find("s=FluxRTCSession\r\n") != std::string::npos);
    FLUX_CHECK(offerStr.find("a=group:BUNDLE 0 1 2\r\n") != std::string::npos);
    FLUX_CHECK(offerStr.find("a=rtpmap:109 H265/90000\r\n") != std::string::npos);
    FLUX_CHECK(offerStr.find("a=sctp-port:5000\r\n") != std::string::npos);

    // Feed publisher offer into subscriber session via FluxSdp::parse + parseRemoteSdp
    FluxPeerInfo subInfo{};
    fluxrtc::initPeerInfo(subInfo);
    subInfo.direction = FluxRecvonly;
    subInfo.rtc.isControlled = fluxtrue;

    FluxRtcSession subSession;
    subSession.isControlled = fluxtrue;
    subSession.context.peerInfo = &subInfo;
    subSession.context.peerCallback = &cb;
    subSession.context.init();

    FluxSdp remoteSdp;
    FLUX_CHECK(remoteSdp.parse(offerStr) == Flux_Ok);
    FLUX_CHECK(fluxrtc::sdp::parseRemoteSdp(&subSession, remoteSdp) == Flux_Ok);

    FLUX_CHECK(std::strcmp(subSession.ice.session.remote_ufrag, pubSession.ice.session.local_ufrag) == 0);
    FLUX_CHECK(std::strcmp(subSession.ice.session.remoteIcePwd, pubSession.ice.session.localIcePwd) == 0);
    FLUX_CHECK(subSession.context.audioDirection == FluxRecvonly);
    FLUX_CHECK(subSession.context.videoDirection == FluxRecvonly);
    FLUX_CHECK(subSession.context.audioTrack.ssrc == pubSession.context.audioSsrc);
    FLUX_CHECK(!subSession.context.videoTracks.empty());
    FLUX_CHECK(subSession.context.videoTracks[0].ssrc == pubSession.context.videoSsrc);
    FLUX_CHECK(subSession.context.h265PayloadType == 109);
    FLUX_CHECK(subSession.context.twccId == 6);

    subSession.context.destroy();
    pubSession.context.destroy();

    std::cout << "[PASS] testSessionOfferAnswerNegotiation\n";
}

} // namespace

int main() {
    testCandidateCodec();
    testPayloadAndSsrcEncoding();
    testSdpParseEncodeRoundtrip();
    testSessionOfferAnswerNegotiation();
    std::cout << "ALL SDP TESTS PASSED\n";
    return 0;
}
