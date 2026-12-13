//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#pragma once

#include <rtp/FluxRtcpCommon.h>

#include <cstdint>

namespace fluxrtc::rtcp {

void initXr(FluxRtcpCommon& comm);
int32_t decodeXr(FluxRtcpCommon& comm, ByteBuffer& buffer);
int32_t encodeXr(FluxRtcpCommon& comm, ByteBuffer& buffer);
constexpr uint64_t xrMaxBytes() noexcept { return kRtcpPacketSize; }

} // namespace fluxrtc::rtcp
