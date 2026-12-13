//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#pragma once

#include <internal/util/buffer/FluxBuffer.h>
#include <rtp/FluxRtcpPsfbCommon.h>

#include <cstdint>

namespace fluxrtc::rtcp {

void initRpsi(FluxRtcpCommon& comm);
void destroyRpsi(FluxRtcpCommon& comm) noexcept;
int32_t decodeRpsi(FluxRtcpCommon& comm, ByteBuffer& buffer);
int32_t encodeRpsi(FluxRtcpCommon& comm, ByteBuffer& buffer);
constexpr uint64_t rpsiMaxBytes() noexcept { return kRtcpPacketSize; }

} // namespace fluxrtc::rtcp
