//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#pragma once

#include <internal/util/buffer/FluxBuffer.h>
#include <rtp/FluxRtcpCommon.h>

#include <cstdint>

namespace fluxrtc::rtcp {

void initRR(FluxRtcpCommon& comm);
void destroyRR(FluxRtcpCommon& comm) noexcept;
int32_t decodeRR(FluxRtcpCommon& comm, ByteBuffer& buffer);
int32_t encodeRR(FluxRtcpCommon& comm, ByteBuffer& buffer);
uint64_t rrBytes(const FluxRtcpCommon& comm) noexcept;
void setRRSenderNtp(FluxRtcpCommon& comm, uint64_t ntp);

} // namespace fluxrtc::rtcp
