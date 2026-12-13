//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#pragma once

#include <rtp/FluxRtp.h>

#include <cstdint>

struct FluxRtpHeader {
	uint8_t padding_length = 0;
	uint8_t cc = 0;
	uint8_t payload_type = 0;
	uint8_t version = 0;
	uint16_t sequence = 0;
	uint32_t timestamp = 0;
	uint32_t ssrc = 0;
	int32_t marker = 0;
	int32_t ignore_padding = 0;
	FluxRtpExtensions extensions{};
	uint32_t csrc[15]{};

	int32_t encode(fluxrtc::ByteBuffer& buf) const;
	int32_t decode(fluxrtc::ByteBuffer& buf);
};
