//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#pragma once

#include <internal/rtc/FluxPeerConnection.h>

#include <cstdint>
#include <string_view>

namespace fluxrtc::whip {

int32_t connectZlm(FluxPeer* peer, std::string_view url);

} // namespace fluxrtc::whip
