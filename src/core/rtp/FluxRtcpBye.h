//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#pragma once

#include <internal/util/fluxtype.h>
#include <rtp/FluxRtcpCommon.h>

#include <cstdint>

namespace fluxrtc::rtcp {

void initBye(FluxRtcpCommon& comm);
int32_t encodeBye(FluxRtcpCommon& comm, ByteBuffer& buffer);
int32_t decodeBye(FluxRtcpCommon& comm, ByteBuffer& buffer);

} // namespace fluxrtc::rtcp
