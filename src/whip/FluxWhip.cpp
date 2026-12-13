//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//

#include <internal/rtc/FluxWhip.h>
#include <internal/rtc/FluxPeerConnection.h>

#include "FluxSrsConnection.h"
#include "FluxZlmConnection.h"
#include <internal/util/sys/FluxLog.h>
#include <internal/util/sys/FluxUrl.h>
#include <internal/util/sys/FluxString.h>
#include <internal/util/sys/FluxHttp.h>

#include <cstdlib>
#include <string>

namespace {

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

int32_t fetchWhipSignal(FluxPeer* peer, std::string_view url, std::string& remoteSdp, const char* localSdp) {
	auto parsed = fluxrtc::url::parseHttpUrl(peer->peerInfo.familyType, url);
	if (!parsed) {
		return 1;
	}

	std::string rawResponse;
	if (fluxrtc::http::post(
	        {.isWhip = true,
	         .family = peer->peerInfo.familyType,
	         .host = parsed->server,
	         .port = parsed->port,
	         .apiPath = parsed->stream,
	         .body = localSdp ? std::string_view(localSdp) : std::string_view{}},
	        rawResponse) != Flux_Ok) {
		const size_t bodySep = rawResponse.find("\r\n\r\n");
		if (bodySep != std::string::npos) {
			fluxrtc::log::error("\n%s", rawResponse.c_str() + bodySep + 4);
		}
		fluxrtc::log::error("query whip sdp failure!");
		return 1;
	}

	if (rawResponse.find("201") != std::string::npos &&
	    rawResponse.find("Created") != std::string::npos) {
		const size_t bodySep = rawResponse.find("\r\n\r\n");
		if (bodySep == std::string::npos) {
			return ERROR_RTC_Whip;
		}
		const size_t sdpPos = rawResponse.find("v=0", bodySep);
		if (sdpPos != std::string::npos) {
			remoteSdp = fluxrtc::str::replace(std::string_view(rawResponse).substr(sdpPos), "\r\n", "\n");
			const size_t endPos = remoteSdp.find("\n\n");
			if (endPos != std::string::npos) {
				remoteSdp.resize(endPos);
			}
			appendFallbackUdpCandidate(remoteSdp, parsed->server);
			return Flux_Ok;
		}
	}

	return ERROR_RTC_Whip;
}

int32_t connectWhipPeer(FluxPeer* peer, std::string_view url) {
	int32_t err = Flux_Ok;
	char* localSdp = nullptr;

	peer->peerInfo.iceMode = FluxIceModeLite;
	peer->peerInfo.rtc.iceCandidateType = 0;
	peer->peerInfo.rtc.enableSdpCandidate = fluxfalse;

	if ((err = FluxPeerConnection::createOffer(peer, &localSdp)) != Flux_Ok) {
		return fluxrtc::log::errorCode(err, "create offer fail!");
	}

	if (localSdp) {
		FluxPeerConnection::setLocalDescription(peer, localSdp);
	}

	std::string remoteSdp;
	if ((err = fetchWhipSignal(peer, url, remoteSdp, localSdp)) == Flux_Ok) {
		if (!remoteSdp.empty()) {
			FluxPeerConnection::setRemoteDescription(peer, remoteSdp.data());
		}
	}

	std::free(localSdp);
	return err;
}

} // namespace

namespace fluxrtc::whip {

int32_t connectWhipWhep(FluxPeer* peer, std::string_view url) {
	if (peer == nullptr) {
		return ERROR_RTC_PEERCONNECTION;
	}
	if (FluxPeerConnection::isConnected(peer)) {
		return Flux_Ok;
	}
	return connectWhipPeer(peer, url);
}

int32_t connectSfu(FluxPeer* peer, std::string_view url, int32_t mediaServer) {
	if (peer == nullptr) {
		return ERROR_RTC_PEERCONNECTION;
	}
	if (FluxPeerConnection::isConnected(peer)) {
		return Flux_Ok;
	}
	if (mediaServer == Flux_Server_Zlm) {
		return connectZlm(peer, url);
	}
	if (mediaServer == Flux_Server_Srs) {
		return connectSrs(peer, url);
	}
	return ERROR_RTC_PEERCONNECTION;
}

} // namespace fluxrtc::whip
