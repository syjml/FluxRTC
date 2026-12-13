//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#pragma once

#include <internal/util/fluxavinfo.h>

#include <cstdint>
#include <string_view>

namespace fluxrtc::whip {

int32_t connectWhipWhep(FluxPeer* peer, std::string_view url);
int32_t connectSfu(FluxPeer* peer, std::string_view url, int32_t mediaServer);

} // namespace fluxrtc::whip
