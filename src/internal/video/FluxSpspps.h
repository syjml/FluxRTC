//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#pragma once

#include <internal/util/fluxtype.h>

#include <cstdint>

namespace fluxrtc::spspps {

void getH264RtmpHeader(uint8_t* ps, uint8_t** sps, int32_t* spsLen);
int decodeH264(uint8_t* buf, uint32_t len, int32_t* width, int32_t* height, int32_t* fps);
int32_t decodeH265(uint8_t* payload, uint32_t len, uint32_t* width, uint32_t* height);

} // namespace fluxrtc::spspps
