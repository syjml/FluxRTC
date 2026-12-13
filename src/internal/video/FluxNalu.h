//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
// Standard Annex-B NALU scanning and classification
//
#pragma once

#include <internal/util/fluxavinfo.h>
#include <internal/util/fluxtype.h>

#include <cstdint>

namespace fluxrtc::nalu {

struct Span {
	uint8_t* data = nullptr;    // raw NALU payload without start code
	int32_t nb = 0;             // raw NALU payload length
	int32_t startCodePos = 0;   // start code byte offset in input buffer
	int32_t startCodeLen = 0;   // start code length (3 or 4)
};

int32_t findStartCode(const uint8_t* data, int32_t nb, int32_t* startCodeLen);
bool next(uint8_t* data, int32_t nb, int32_t& cursor, Span& out);

int32_t findH264KeyframePos(uint8_t* data, int32_t nb);
int32_t findH265KeyframePos(uint8_t* data, int32_t nb);

constexpr bool isH264Vcl(uint8_t nalType) noexcept {
	return nalType >= FluxAvcNaluTypeNonIDR && nalType <= FluxAvcNaluTypeIDR;
}

constexpr bool isH264Keyframe(uint8_t nalType) noexcept {
	return nalType == FluxAvcNaluTypeIDR;
}

constexpr bool isH265Vcl(uint8_t nalType) noexcept {
	return nalType <= 31;
}

constexpr bool isH265Keyframe(uint8_t nalType) noexcept {
	return nalType >= FLUX_NAL_UNIT_CODED_SLICE_BLA &&
	       nalType <= FLUX_NAL_UNIT_CODED_SLICE_CRA;
}

constexpr bool isH265Sei(uint8_t nalType) noexcept {
	return nalType == 39 || nalType == 40; // prefix / suffix SEI
}

constexpr bool isH265FirstSlice(const uint8_t* nalu, uint32_t naluSize) noexcept {
	return nalu != nullptr && naluSize >= 3 && (nalu[2] & 0x80) != 0;
}

} // namespace fluxrtc::nalu

using FluxNaluSpan = fluxrtc::nalu::Span;
