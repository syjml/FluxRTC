//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#pragma once

#include <rtp/FluxRtcpCommon.h>

#include <cstdint>
#include <vector>

struct FluxRtcpCompound {
	int32_t nb_bytes = 0;
	int32_t nb_data = 0;
	char* data = nullptr;
	std::vector<FluxRtcpCommon> rtcpVector;

	FluxRtcpCompound() = default;
	~FluxRtcpCompound() = default;

	FluxRtcpCompound(const FluxRtcpCompound&) = delete;
	FluxRtcpCompound& operator=(const FluxRtcpCompound&) = delete;

	void init();
	void clear() noexcept;
	int32_t add(FluxRtcpCommon&& rtcp);
	int32_t decode(fluxrtc::ByteBuffer& buffer);
	int32_t encode(fluxrtc::ByteBuffer& buffer);
	static constexpr uint64_t maxBytes() noexcept { return kRtcpPacketSize; }
};
