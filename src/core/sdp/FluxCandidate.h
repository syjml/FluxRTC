//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#pragma once

#include <internal/util/buffer/FluxBuffer.h>
#include <internal/util/fluxavinfo.h>
#include <internal/util/fluxtype.h>
#include <internal/util/sys/FluxSocket.h>

#include <cstdint>
#include <string>
#include <string_view>

struct FluxCandidate {
	FluxIceCandidateType candidateType{};
	uint32_t priority = 0;
	FluxSocketProtocol socketProtocol{};
	fluxrtc::net::IpAddress address{};

	int32_t parse(std::string_view candidateStr, FluxIpFamilyType familyType);
	int32_t toBuffer(int32_t foundation, fluxrtc::ByteBuffer& os) const;
	[[nodiscard]] std::string toString(int32_t foundation) const;
	[[nodiscard]] std::string toJson(int32_t foundation, std::string_view ufrag,
	                                 std::string_view stunStr = {}) const;
};
