//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#pragma once

#include <internal/util/fluxavinfo.h>
#include <rtc/FluxRtcSession.h>
#include <sdp/FluxRtcSdp.h>

#include <cstdint>

namespace fluxrtc::sdp {

int32_t genLocalSdp(FluxRtcSession* session, int32_t localport, char** psdp,
                    FluxRtcDirection audioRole, FluxRtcDirection videoRole, FluxIceMode iceMode);
int32_t genLocalSdpBuffer(FluxRtcSession* session, int32_t localport, char* dst,
                          FluxRtcDirection audioRole, FluxRtcDirection videoRole, FluxIceMode iceMode);
int32_t parseRemoteSdp(FluxRtcSession* session, FluxSdp& sdp);

} // namespace fluxrtc::sdp
