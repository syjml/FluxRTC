//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//

#include <sdp/FluxCandidate.h>

#include <internal/util/sys/FluxLog.h>
#include <internal/util/sys/FluxString.h>

#include <nlohmann/json.hpp>

#include <string>

namespace {

constexpr std::string_view kCandidateTypeHost = "host";
constexpr std::string_view kCandidateTypeSrflx = "srflx";
constexpr std::string_view kCandidateTypeRelay = "relay";
constexpr std::string_view kCRLF = "\r\n";

constexpr const char* candidateTypeName(FluxIceCandidateType type) noexcept {
	switch (type) {
		case FluxIceHost: return "host";
		case FluxIceServerReflexive: return "srflx";
		case FluxIceRelayed: return "relay";
		default: return "";
	}
}

uint32_t defaultCandidatePriority(int32_t componentId = 1) noexcept {
	return static_cast<uint32_t>((1u << 24) * 126u + (1u << 8) * 65535u + (256u - static_cast<uint32_t>(componentId)));
}

} // namespace

int32_t FluxCandidate::parse(std::string_view candidateStr, FluxIpFamilyType familyType) {
	const auto tokens = fluxrtc::str::splitAny(candidateStr, " ");
	if (tokens.size() < 8) {
		return fluxrtc::log::errorCode(ERROR_RTC_SDP_DECODE, "invalid candidate line=%.*s",
		                               static_cast<int>(candidateStr.size()), candidateStr.data());
	}

	socketProtocol = (tokens[2] == "udp") ? Flux_Socket_Protocol_Udp : Flux_Socket_Protocol_Tcp;
	address.set(const_cast<char*>(tokens[4].c_str()),
	            static_cast<uint16_t>(fluxrtc::str::parseInt64(tokens[5])),
	            familyType, socketProtocol);

	if (tokens[7].starts_with(kCandidateTypeHost)) {
		candidateType = FluxIceHost;
	} else if (tokens[7].starts_with(kCandidateTypeSrflx)) {
		candidateType = FluxIceServerReflexive;
	} else if (tokens[7].starts_with(kCandidateTypeRelay)) {
		candidateType = FluxIceRelayed;
	}
	return Flux_Ok;
}

int32_t FluxCandidate::toBuffer(int32_t foundation, fluxrtc::ByteBuffer& os) const {
	// @see: https://tools.ietf.org/html/draft-ietf-ice-rfc5245bis-00#section-4.2
	const int32_t componentId = 1;
	const uint32_t prio = defaultCandidatePriority(componentId);

	char ip[64]{};
	address.writeIpString(ip, sizeof(ip));

	std::string line;
	line.reserve(128);
	line += "a=candidate:";
	line += std::to_string(foundation);
	line += ' ';
	line += std::to_string(componentId);
	if (socketProtocol == Flux_Socket_Protocol_Udp) {
		line += " udp ";
	} else if (socketProtocol == Flux_Socket_Protocol_Tcp) {
		line += " tcp ";
	}
	line += std::to_string(prio);
	line += ' ';
	line += ip;
	line += ' ';
	line += std::to_string(address.port());
	line += " typ ";
	line += candidateTypeName(candidateType);
	line += " generation 0";
	line += kCRLF;

	os.writeBytes(line.data(), static_cast<int32_t>(line.size()));
	return Flux_Ok;
}

std::string FluxCandidate::toString(int32_t foundation) const {
	char buf[512]{};
	fluxrtc::ByteBuffer os;
	os.reset(buf, sizeof(buf));
	toBuffer(foundation, os);
	return std::string(os.data(), static_cast<size_t>(os.pos()));
}

std::string FluxCandidate::toJson(int32_t foundation, std::string_view ufrag,
                                  std::string_view stunStr) const {
	const int32_t componentId = 1;
	const uint32_t prio = defaultCandidatePriority(componentId);

	char ip[64]{};
	address.writeIpString(ip, sizeof(ip));

	std::string payload;
	payload.reserve(160);
	payload += "candidate:";
	payload += std::to_string(foundation);
	payload += ' ';
	payload += std::to_string(componentId);
	if (socketProtocol == Flux_Socket_Protocol_Udp) {
		payload += " udp ";
	} else if (socketProtocol == Flux_Socket_Protocol_Tcp) {
		payload += " tcp ";
	}
	payload += std::to_string(prio);
	payload += ' ';
	payload += ip;
	payload += ' ';
	payload += std::to_string(address.port());
	payload += " typ ";
	payload += candidateTypeName(candidateType);
	if (candidateType == FluxIceServerReflexive && !stunStr.empty()) {
		payload += stunStr;
	}
	payload += " generation 0 ufrag ";
	payload += ufrag;
	payload += " network-cost 999";

	const nlohmann::json obj = {
	    {"candidate", payload},
	    {"sdpMid", "0"},
	    {"sdpMLineIndex", foundation},
	    {"usernameFragment", std::string(ufrag)},
	};
	return obj.dump();
}
