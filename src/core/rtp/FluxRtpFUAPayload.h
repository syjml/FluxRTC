//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#pragma once

#include <internal/util/fluxavinfo.h>
#include <rtp/FluxRtp.h>

#include <cstdint>

struct FuaH264DataCache {
	int32_t start = 0;
	int32_t end = 0;
	FluxAvcNaluType nri = FluxAvcNaluTypeReserved;
	FluxAvcNaluType nalu_type = FluxAvcNaluTypeReserved;

	int32_t decode(fluxrtc::ByteBuffer& buf);
};

struct FuaH265DataCache {
	int32_t start = 0;
	int32_t end = 0;
	FluxHevcNaluType nri{};
	FluxHevcNaluType nalu_type{};
	uint8_t header1 = 0;

	int32_t decode(fluxrtc::ByteBuffer& buf);
};

struct FluxFuaH264Data {
	int32_t start = 0;
	int32_t end = 0;
	FluxAvcNaluType nri = FluxAvcNaluTypeReserved;
	FluxAvcNaluType nalu_type = FluxAvcNaluTypeReserved;
	int32_t nb = 0;
	char* payload = nullptr;

	int32_t encode(fluxrtc::ByteBuffer& buf) const;
};

struct FluxFuaH265Data {
	int32_t start = 0;
	int32_t end = 0;
	FluxHevcNaluType nri{};
	FluxHevcNaluType nalu_type{};
	uint8_t header1 = 0;
	int32_t nb = 0;
	char* payload = nullptr;

	int32_t encode(fluxrtc::ByteBuffer& buf) const;
};
