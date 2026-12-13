//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#pragma once

#include <internal/util/buffer/FluxBuffer.h>
#include <sdp/FluxCandidate.h>
#include <sdp/FluxMediaPayloadType.h>
#include <sdp/FluxSSRCInfo.h>

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

struct FluxSessionInfo {
	std::string ice_ufrag;
	std::string ice_pwd;
	std::string ice_options;
	std::string fingerprint_algo;
	std::string fingerprint;
	std::string setup;

	int32_t encode(fluxrtc::ByteBuffer& os, FluxIceMode iceMode) const;
	int32_t parseAttribute(std::string_view attribute, std::string_view value);
};

struct FluxExtmap {
	int32_t mapid = 0;
	std::string extmap;
};

struct FluxMediaDesc {
	FluxIpFamilyType familyType = Flux_IpFamilyType_IPV4;
	int32_t port = 0;
	int32_t sctp_port = 0;
	int32_t rtcp_mux = 0;
	int32_t rtcp_rsize = 0;

	FluxIceMode iceMode = FluxIceModeFull;

	int32_t sendonly = 0;
	int32_t recvonly = 0;
	int32_t sendrecv = 0;
	int32_t inactive = 0;

	std::string type;
	std::string mid;
	std::string msid;
	std::string msid_tracker;
	std::string protos;

	FluxSessionInfo session_info;
	std::vector<FluxMediaPayloadType> payload_types;
	std::vector<FluxCandidate> candidates;
	std::vector<FluxSSRCGroup> ssrc_groups;
	std::vector<FluxSSRCInfo> ssrc_infos;
	std::vector<FluxExtmap> extmaps;

	int32_t encode(fluxrtc::ByteBuffer& os) const;
	int32_t updateMsid(std::string_view id);
	int32_t parseLine(std::string_view line);

	FluxMediaPayloadType* findPayloadType(int32_t payloadType);
	[[nodiscard]] bool hasEncodingName(std::string_view encodingName) const;
	FluxSSRCInfo& fetchOrCreateSsrcInfo(uint32_t ssrc);
};
