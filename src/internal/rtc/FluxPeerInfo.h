//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#pragma once

#include <internal/util/fluxavinfo.h>

namespace fluxrtc {

void initPeerInfo(FluxPeerInfo& peerInfo);
void initPeerInfo(FluxPeerInfo& peerInfo, const FluxAVInfo& avinfo);

} // namespace fluxrtc
