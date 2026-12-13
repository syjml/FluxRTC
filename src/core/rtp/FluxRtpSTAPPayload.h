//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#pragma once

#include <internal/util/fluxavinfo.h>
#include <internal/util/sys/FluxVector.h>
#include <rtp/FluxRtp.h>

#include <cstdint>

struct FluxRtpSTAPData {
	int32_t nri = 0;
	uint32_t nb = 0;
	char* payload = nullptr;
	fluxrtc::Vector<FluxSample> nalus;

	FluxRtpSTAPData() = default;
	~FluxRtpSTAPData();

	FluxRtpSTAPData(const FluxRtpSTAPData&) = delete;
	FluxRtpSTAPData& operator=(const FluxRtpSTAPData&) = delete;

	void init();
	void reset();

	FluxSample* getH264Sps();
	FluxSample* getH264Pps();
	FluxSample* getH265Vps();
	FluxSample* getH265Sps();
	FluxSample* getH265Pps();

	int32_t decodeH264(fluxrtc::ByteBuffer& buf);
	int32_t encodeH264(fluxrtc::ByteBuffer& buf) const;
	int32_t decodeH265(fluxrtc::ByteBuffer& buf);
	int32_t encodeH265(fluxrtc::ByteBuffer& buf) const;
};
