//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#pragma once

#include <internal/util/buffer/FluxBuffer.h>
#include <internal/util/fluxrtptype.h>
#include <rtp/FluxRtcp.h>

#include <cstdint>

namespace fluxrtc::rtcp {

int32_t decodeCommon(FluxRtcpCommon& comm, ByteBuffer& buffer);
int32_t encodeCommon(FluxRtcpCommon& comm, ByteBuffer& buffer);
uint64_t commonBytes(const FluxRtcpCommon& comm) noexcept;
int32_t decodeHeader(FluxRtcpCommon& comm, ByteBuffer& buffer);
int32_t encodeHeader(const FluxRtcpCommon& comm, ByteBuffer& buffer);
int32_t encodeHeader(const FluxRtcpHeader& header, uint32_t ssrc, ByteBuffer& buffer);

} // namespace fluxrtc::rtcp
