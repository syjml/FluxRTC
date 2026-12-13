//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#pragma once

#include <rtp/FluxRtcpCommon.h>

#include <cstdint>

namespace fluxrtc::rtcp {

void initSR(FluxRtcpCommon& comm);
void destroySR(FluxRtcpCommon& comm) noexcept;
int32_t decodeSR(FluxRtcpCommon& comm, ByteBuffer& buffer);
int32_t encodeSR(FluxRtcpCommon& comm, ByteBuffer& buffer);
uint64_t srBytes(const FluxRtcpCommon& comm) noexcept;

} // namespace fluxrtc::rtcp
