//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#pragma once

#include <internal/util/fluxtype.h>
#include <rtp/FluxRtcpCommon.h>
#include <rtp/FluxRtp.h>

#include <cstdint>

struct FluxPidBlp {
	uint16_t pid = 0;
	uint16_t blp = 0;
	bool inUse = false;
};

namespace fluxrtc::rtcp {

void initNack(FluxRtcpCommon& comm, uint32_t ssrc);
void destroyNack(FluxRtcpCommon& comm) noexcept;
void resetNackHeader(FluxRtcpCommon& comm, uint32_t ssrc);

int32_t decodeNack(FluxRtcpCommon& comm, ByteBuffer& buffer);
int32_t encodeNack(FluxRtcpCommon& comm, ByteBuffer& buffer);
constexpr uint64_t nackMaxBytes() noexcept { return kRtcpPacketSize; }

} // namespace fluxrtc::rtcp
