//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#pragma once

#include <internal/util/fluxtype.h>

#include <cstdint>

namespace fluxrtc::math {

/// Signed 16-bit wrap-around distance between two RTP sequence numbers.
[[nodiscard]] constexpr int16_t rtpSeqDistance(uint16_t prevValue, uint16_t value) noexcept {
    return static_cast<int16_t>(value - prevValue);
}

/// Converts normalized float PCM [-1.0, 1.0] to 16-bit signed PCM.
[[nodiscard]] constexpr int16_t floatToInt16(float value) noexcept {
    return static_cast<int16_t>(value * 32767.0f + 0.5f);
}

/// Converts 16-bit signed PCM to normalized float PCM.
[[nodiscard]] constexpr float int16ToFloat(int16_t value) noexcept {
    return static_cast<float>(value) / 32767.0f;
}

/// Thread-safe pseudo-random 64-bit unsigned integer generator.
[[nodiscard]] uint64_t randomU64();

/// Inserts @p value into an RTP-sequence-ordered uint16_t array (no duplicates).
/// Returns Flux_Ok if inserted, or 1 if already present.
int32_t insertSortedUint16(uint16_t* array, uint16_t value, uint32_t* length);

} // namespace fluxrtc::math
