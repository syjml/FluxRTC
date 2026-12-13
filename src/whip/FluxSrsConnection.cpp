//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//

#include <FluxSrsConnection.h>

#include <internal/util/sys/FluxLog.h>
#include <internal/util/sys/FluxUrl.h>
#include <internal/util/sys/FluxString.h>
#include <internal/util/sys/FluxHttp.h>

#include <nlohmann/json.hpp>

#include <cstdio>
#include <cstdlib>
#include <string>

namespace {

struct SrsSdpResponse {
	int32_t retcode = 0;
	std::string serverIp;
	std::string sdp;
	std::string sessionid;
};

int32_t querySrsSdp(FluxPeer* peer, SrsSdpResponse& srs, const std::string& ip,
                    int32_t port, const char* purl, const std::string& body) {
	std::string response;
	if (fluxrtc::http::post(
	        {.isWhip = false,
	         .family = peer->peerInfo.familyType,
	         .host = ip,
	         .port = port,
	         .apiPath = purl ? purl : "",
	         .body = body},
	        response) != Flux_Ok) {
		return fluxrtc::log::errorCode(1, "query srs sdp failure!");
	}

	const size_t jsonPos = response.find('{');
	if (jsonPos == std::string::npos) {
		return ERROR_STRING;
	}

	const auto parsed = nlohmann::json::parse(response.begin() + static_cast<std::ptrdiff_t>(jsonPos),
	                                          response.end(), nullptr, false);
	if (parsed.is_discarded() || !parsed.is_object()) {
		fluxrtc::log::error("read srs response json error!");
		return ERROR_STRING;
	}

	if (const auto it = parsed.find("code"); it != parsed.end() && it->is_number_integer()) {
		srs.retcode = it->get<int32_t>();
		if (srs.retcode != 0) {
			return ERROR_SERVER_ConnectFailure;
		}
	}

	if (const auto it = parsed.find("server"); it != parsed.end() && it->is_string()) {
		srs.serverIp = it->get<std::string>();
	}
	if (const auto it = parsed.find("sessionid"); it != parsed.end() && it->is_string()) {
		srs.sessionid = it->get<std::string>();
	}
	if (const auto it = parsed.find("sdp"); it != parsed.end() && it->is_string()) {
		srs.sdp = fluxrtc::str::replace(it->get_ref<const std::string&>(), "\r\n", "\n");
	}

	return Flux_Ok;
}

int32_t fetchSrsSignal(FluxPeer* peer, std::string_view url, SrsSdpResponse& srs, const char* sdp) {
	const FluxRtcDirection role = peer->peerInfo.direction;
	const char* roleStr = (role == FluxRecvonly) ? "play" : "publish";

	auto urlData = fluxrtc::url::parseMediaUrl(peer->peerInfo.familyType, url);
	if (!urlData) {
		return 1;
	}

	char apiStr[256]{};
	char streamurl[1024]{};
	char apiurl[512]{};

	std::snprintf(apiStr, sizeof(apiStr), "http://%s:%d/rtc/v1/%s/",
	              urlData->server.c_str(), urlData->port, roleStr);
	std::snprintf(streamurl, sizeof(streamurl), "webrtc://%s:%d/%s/%s",
	              urlData->server.c_str(), urlData->port,
	              urlData->app.c_str(), urlData->stream.c_str());

	const nlohmann::json req = {
	    {"capi", apiStr},
	    {"streamurl", streamurl},
	    {"clientip", nullptr},
	    {"sdp", sdp ? sdp : ""},
	};

	std::snprintf(apiurl, sizeof(apiurl), "rtc/v1/%s/", roleStr);
	return querySrsSdp(peer, srs, urlData->server, urlData->port, apiurl, req.dump());
}

} // namespace

namespace fluxrtc::whip {

int32_t connectSrs(FluxPeer* peer, std::string_view url) {
	int32_t err = Flux_Ok;
	char* tsdp = nullptr;
	SrsSdpResponse srs;

	peer->peerInfo.iceMode = FluxIceModeLite;
	peer->peerInfo.rtc.iceCandidateType = 0;
	peer->peerInfo.rtc.enableSdpCandidate = fluxfalse;
	FluxPeerConnection::createOffer(peer, &tsdp);
	FluxPeerConnection::setLocalDescription(peer, tsdp);

	if ((err = fetchSrsSignal(peer, url, srs, tsdp)) == Flux_Ok) {
		FluxPeerConnection::setRemoteDescription(peer, srs.sdp.data());
	}
	std::free(tsdp);
	return err;
}

} // namespace fluxrtc::whip
