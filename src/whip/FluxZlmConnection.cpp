//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//

#include <FluxZlmConnection.h>

#include <internal/util/fluxtype.h>
#include <internal/util/sys/FluxLog.h>
#include <internal/util/sys/FluxUrl.h>
#include <internal/util/sys/FluxHttp.h>
#include <internal/util/sys/FluxString.h>

#include <nlohmann/json.hpp>

#include <cstdio>
#include <cstdlib>
#include <string>

namespace {

struct ZlmSdpResponse {
	int32_t retcode = 0;
	std::string sdp;
	std::string id;
};

void appendFallbackUdpCandidate(std::string& sdp, std::string_view serverIp) {
	if (sdp.empty() || serverIp.empty()) {
		return;
	}
	bool hasServerHost = false;
	std::string fallbackPort;
	const auto lines = fluxrtc::str::splitAny(sdp, "\n");
	for (const std::string& rawLine : lines) {
		std::string_view line(rawLine);
		if (!line.empty() && line.back() == '\r') {
			line.remove_suffix(1);
		}
		if (!line.starts_with("a=candidate:")) {
			continue;
		}
		const auto tokens = fluxrtc::str::splitAny(line.substr(12), " ");
		if (tokens.size() < 8) {
			continue;
		}
		if (!fluxrtc::str::equalsIgnoreCase(tokens[2], "udp")) {
			continue;
		}
		if (tokens[4] == serverIp) {
			hasServerHost = true;
			break;
		}
		if (fallbackPort.empty()) {
			fallbackPort = tokens[5];
		}
	}
	if (!hasServerHost && !fallbackPort.empty()) {
		if (!sdp.empty() && sdp.back() != '\n') {
			sdp.push_back('\n');
		}
		sdp += "a=candidate:fluxfallback 1 udp 100 ";
		sdp += serverIp;
		sdp += ' ';
		sdp += fallbackPort;
		sdp += " typ host\n";
	}
}

int32_t queryZlmSdp(FluxPeer* peer, ZlmSdpResponse& zlm, const std::string& ip,
                    int32_t port, const char* purl, const char* psdp) {
	std::string response;
	if (fluxrtc::http::post(
	        {.isWhip = false,
	         .family = peer->peerInfo.familyType,
	         .host = ip,
	         .port = port,
	         .apiPath = purl ? purl : "",
	         .body = psdp ? std::string_view(psdp) : std::string_view{}},
	        response) != Flux_Ok) {
		return fluxrtc::log::errorCode(1, "query zlm sdp failure!");
	}

	const size_t jsonPos = response.find('{');
	if (jsonPos == std::string::npos) {
		return ERROR_STRING;
	}

	const auto parsed = nlohmann::json::parse(response.begin() + static_cast<std::ptrdiff_t>(jsonPos),
	                                          response.end(), nullptr, false);
	if (parsed.is_discarded() || !parsed.is_object()) {
		fluxrtc::log::error("read zlm response json error!");
		return ERROR_STRING;
	}

	if (const auto it = parsed.find("code"); it != parsed.end() && it->is_number_integer()) {
		zlm.retcode = it->get<int32_t>();
		if (zlm.retcode != 0) {
			return ERROR_SERVER_ConnectFailure;
		}
	}

	if (const auto it = parsed.find("id"); it != parsed.end() && it->is_string()) {
		zlm.id = it->get<std::string>();
	}
	if (const auto it = parsed.find("sdp"); it != parsed.end() && it->is_string()) {
		zlm.sdp = fluxrtc::str::replace(it->get_ref<const std::string&>(), "\r\n", "\n");
	}

	return Flux_Ok;
}

int32_t fetchZlmSignal(FluxPeer* peer, std::string_view url, ZlmSdpResponse& zlm, const char* sdp) {
	auto urlData = fluxrtc::url::parseMediaUrl(peer->peerInfo.familyType, url);
	if (!urlData) {
		return 1;
	}

	char apiurl[1024]{};
	const FluxRtcDirection role = peer->peerInfo.direction;
	std::snprintf(apiurl, sizeof(apiurl), "index/api/webrtc?app=%s&stream=%s&type=%s",
	              urlData->app.c_str(), urlData->stream.c_str(), role == FluxRecvonly ? "play" : "push");
	const int32_t err = queryZlmSdp(peer, zlm, urlData->server, urlData->port, apiurl, sdp);
	if (err == Flux_Ok) {
		appendFallbackUdpCandidate(zlm.sdp, urlData->server);
	}
	return err;
}

} // namespace

namespace fluxrtc::whip {

int32_t connectZlm(FluxPeer* peer, std::string_view url) {
	int32_t err = Flux_Ok;
	ZlmSdpResponse zlm;
	char* sdp = nullptr;

	peer->peerInfo.iceMode = FluxIceModeLite;
	peer->peerInfo.rtc.iceCandidateType = 0;
	peer->peerInfo.rtc.enableSdpCandidate = fluxfalse;

	FluxPeerConnection::createOffer(peer, &sdp);
	std::string localSdp = sdp ? fluxrtc::str::replace(sdp, "\r\n", "\n") : std::string{};
	FluxPeerConnection::setLocalDescription(peer, localSdp.data());

	if ((err = fetchZlmSignal(peer, url, zlm, localSdp.c_str())) == Flux_Ok) {
		FluxPeerConnection::setRemoteDescription(peer, zlm.sdp.data());
	}

	std::free(sdp);
	return err;
}

} // namespace fluxrtc::whip
