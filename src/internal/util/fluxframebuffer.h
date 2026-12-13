//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#pragma once

#include <internal/util/fluxavinfo.h>

namespace fluxrtc::frame {

void copy(const FluxFrame& src, FluxFrame& dst);
void copyBuffer(const FluxFrame& src, FluxFrame& dst);
void copyMetadata(const FluxFrame& src, FluxFrame& dst);

} // namespace fluxrtc::frame
