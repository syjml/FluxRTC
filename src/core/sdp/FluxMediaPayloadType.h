//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#pragma once

#include <internal/util/buffer/FluxBuffer.h>
#include <internal/util/fluxtype.h>

#include <cstdint>
#include <string>
#include <vector>

struct FluxMediaPayloadType {
	int32_t payload_type = 0;
	std::string encoding_name;
	int32_t clock_rate = 0;
	std::string encoding_param;
	std::string format_specific_param;
	std::vector<std::string> rtcp_fb;

	int32_t encode(fluxrtc::ByteBuffer& os) const;
};
