//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#pragma once

#include <internal/util/buffer/FluxBuffer.h>
#include <internal/util/fluxtype.h>

#include <cstdint>

struct FluxRtpRawData {
	int32_t nb = 0;
	char* payload = nullptr;

	int32_t encode(fluxrtc::ByteBuffer& buf) const;
	int32_t decode(fluxrtc::ByteBuffer& buf);
};
