//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#pragma once

#include <internal/ssl/FluxSsl.h>
#include <internal/stream/FluxStreamType.h>
#include <sdp/FluxMediaDesc.h>
#include <sdp/FluxMediaPayloadType.h>

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace fluxrtc::sdp {
inline constexpr std::string_view kTwccExtUri =
    "http://www.ietf.org/id/draft-holmer-rmcat-transport-wide-cc-extensions-01";
} // namespace fluxrtc::sdp

struct FluxSessionConfig {
	std::string dtls_role;
	std::string dtls_version;
};

struct FluxSdp {
	bool in_media_session = false;
	int64_t start_time = 0;
	int64_t end_time = 0;

	FluxIceMode iceMode = FluxIceModeFull;
	FluxSessionInfo session_info;
	FluxSessionConfig session_config;
	FluxSessionConfig session_negotiate;

	std::vector<std::string> groups;
	std::string group_policy;

	std::string msid_semantic;
	std::vector<std::string> msids;

	std::vector<FluxMediaDesc> media_descs;

	std::string version = "0";
	std::string username;
	std::string session_id;
	std::string session_version;
	std::string nettype;
	std::string addrtype;
	std::string unicast_address;
	std::string session_name;

	int32_t encode(fluxrtc::ByteBuffer& os) const;
	int32_t parse(std::string_view sdpStr);

	FluxMediaDesc* findMediaDesc(std::string_view type);
	[[nodiscard]] bool isUnified() const noexcept { return media_descs.size() > 2; }
	int32_t updateMsid(std::string_view id);
};
