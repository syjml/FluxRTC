//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
// Standard Annex-B NALU scanning (3-byte and 4-byte start codes)
//
#include <internal/video/FluxNalu.h>

#include <internal/util/fluxavinfo.h>

namespace fluxrtc::nalu {

int32_t findStartCode(const uint8_t* data, int32_t nb, int32_t* startCodeLen) {
	if (data == nullptr || nb < 3) {
		return -1;
	}

	int32_t i = 0;
	while (i <= nb - 3) {
		if (data[i] == 0x00 && data[i + 1] == 0x00) {
			if (i <= nb - 4 && data[i + 2] == 0x00 && data[i + 3] == 0x01) {
				if (startCodeLen != nullptr) *startCodeLen = 4;
				return i;
			}
			if (data[i + 2] == 0x01) {
				if (startCodeLen != nullptr) *startCodeLen = 3;
				return i;
			}
		}
		++i;
	}
	return -1;
}

bool next(uint8_t* data, int32_t nb, int32_t& cursor, Span& out) {
	if (data == nullptr || nb <= 0) {
		return false;
	}

	while (cursor < nb) {
		int32_t scLen = 0;
		const int32_t relPos = findStartCode(data + cursor, nb - cursor, &scLen);
		if (relPos < 0) {
			cursor = nb;
			return false;
		}

		const int32_t scPos = cursor + relPos;
		const int32_t naluStart = scPos + scLen;
		if (naluStart >= nb) {
			cursor = nb;
			return false;
		}

		int32_t nextScLen = 0;
		const int32_t nextRel = findStartCode(data + naluStart, nb - naluStart, &nextScLen);
		int32_t naluEnd = nb;
		if (nextRel >= 0) {
			naluEnd = naluStart + nextRel;
			cursor = naluEnd;
		} else {
			cursor = nb;
		}

		if (naluEnd > naluStart) {
			out.data = data + naluStart;
			out.nb = naluEnd - naluStart;
			out.startCodePos = scPos;
			out.startCodeLen = scLen;
			return true;
		}
	}

	return false;
}

int32_t findH264KeyframePos(uint8_t* data, int32_t nb) {
	int32_t cursor = 0;
	Span nalu{};
	while (next(data, nb, cursor, nalu)) {
		if (nalu.nb >= 1 && isH264Keyframe(nalu.data[0] & kNalTypeMask)) {
			return nalu.startCodePos;
		}
	}
	return -1;
}

int32_t findH265KeyframePos(uint8_t* data, int32_t nb) {
	int32_t cursor = 0;
	Span nalu{};
	while (next(data, nb, cursor, nalu)) {
		if (nalu.nb >= 2 && isH265Keyframe(FLUX_HEVC_NALU_TYPE(nalu.data[0]))) {
			return nalu.startCodePos;
		}
	}
	return -1;
}

} // namespace fluxrtc::nalu
