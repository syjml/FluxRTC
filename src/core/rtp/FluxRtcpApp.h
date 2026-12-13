//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#pragma once

#include <internal/util/buffer/FluxBuffer.h>
#include <rtp/FluxRtcpCommon.h>
#include <rtp/FluxRtcpPsfbCommon.h>

#include <cstdint>

namespace fluxrtc::rtcp {

void initApp(FluxRtcpCommon& comm);
void destroyApp(FluxRtcpCommon& comm) noexcept;
int32_t encodeApp(FluxRtcpCommon& comm, ByteBuffer& buffer);
int32_t decodeApp(FluxRtcpCommon& comm, ByteBuffer& buffer);
bool isApp(const uint8_t* data, int32_t nbData);
uint64_t appBytes(const FluxRtcpCommon& comm) noexcept;
int32_t setAppPayload(FluxRtcpCommon& comm, const uint8_t* payload, int32_t len);

} // namespace fluxrtc::rtcp
