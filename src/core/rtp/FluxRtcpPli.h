//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#pragma once

#include <rtp/FluxRtcpPsfbCommon.h>

#include <cstdint>

namespace fluxrtc::rtcp {

void initPli(FluxRtcpCommon& comm);
int32_t encodePli(FluxRtcpCommon& comm, ByteBuffer& buffer);
int32_t decodePli(FluxRtcpCommon& comm, ByteBuffer& buffer);
constexpr uint64_t pliBytes() noexcept { return 12; }

} // namespace fluxrtc::rtcp
