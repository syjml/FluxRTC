//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#pragma once

#include <cstdint>

namespace fluxrtc::rtp {

/// Generates a monotonically increasing thread-safe SSRC seeded from process ID.
[[nodiscard]] uint32_t generateSsrc();

/// Computes IEEE 802.3 CRC-32 over @p buf (length @p size), chaining from @p previous.
[[nodiscard]] uint32_t crc32Ieee(const void* buf, int32_t size, uint32_t previous = 0);

} // namespace fluxrtc::rtp
