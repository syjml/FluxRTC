//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#pragma once

#include <rtp/FluxRtcpCommon.h>

#include <cstdint>

namespace fluxrtc::rtcp {

void initPsfb(FluxRtcpCommon& comm);
int32_t decodePsfb(FluxRtcpCommon& comm, ByteBuffer& buffer);
int32_t encodePsfb(FluxRtcpCommon& comm, ByteBuffer& buffer);
constexpr uint64_t psfbMaxBytes() noexcept { return kRtcpPacketSize; }

} // namespace fluxrtc::rtcp
