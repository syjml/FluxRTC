//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#pragma once

#include <internal/util/buffer/FluxBuffer.h>
#include <rtp/FluxRtcpPsfbCommon.h>

#include <cstdint>

namespace fluxrtc::rtcp {

void initSli(FluxRtcpCommon& comm, uint32_t senderSsrc);
void destroySli(FluxRtcpCommon& comm) noexcept;
int32_t encodeSli(FluxRtcpCommon& comm, ByteBuffer& buffer);
int32_t decodeSli(FluxRtcpCommon& comm, ByteBuffer& buffer);

} // namespace fluxrtc::rtcp
