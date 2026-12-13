//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#pragma once

#include <cstddef>
#include <cstdint>
#include <span>

namespace fluxrtc::audio {

inline constexpr size_t kDefaultAudioFrameSize = 4096;
inline constexpr int32_t kMaxMixVolume = 128;

enum class MixAlgorithm {
    SaturatingSum, // Linear sum clamped to PCM16 range
    AdaptiveGain,  // Dynamic gain attenuation on overflow with smooth cross-frame recovery
    Average,       // Arithmetic mean (dst + src) / 2
    SoftClip,      // Non-linear soft clipping: a + b - (a * b) / 32767
};

// Stateful C++20 PCM16 audio mixer.
// Maintains adaptive gain state across consecutive frames to avoid boundary clicks.
class AudioMixer {
public:
    explicit AudioMixer(
        MixAlgorithm algorithm = MixAlgorithm::SaturatingSum,
        int32_t volume = kMaxMixVolume) noexcept;

    void setAlgorithm(MixAlgorithm algorithm) noexcept { algorithm_ = algorithm; }
    [[nodiscard]] MixAlgorithm algorithm() const noexcept { return algorithm_; }

    void setVolume(int32_t volume) noexcept;
    [[nodiscard]] int32_t volume() const noexcept { return volume_; }

    [[nodiscard]] double adaptiveGain() const noexcept { return adaptiveGain_; }
    void reset() noexcept { adaptiveGain_ = 1.0; }

    // Mixes 16-bit signed PCM samples in `src` into `dst` in place.
    void mix(std::span<int16_t> dst, std::span<const int16_t> src) noexcept;
    void mix(std::span<int16_t> dst, std::span<const int16_t> src, int32_t volumeOverride) noexcept;

    // Little-endian byte-span overloads for unaligned 16-bit PCM byte buffers.
    void mixBytes(std::span<uint8_t> dst, std::span<const uint8_t> src) noexcept;
    void mixBytes(std::span<uint8_t> dst, std::span<const uint8_t> src, int32_t volumeOverride) noexcept;

private:
    [[nodiscard]] int16_t mixSample(int16_t dstSample, int16_t srcSample, int32_t volume) noexcept;

    MixAlgorithm algorithm_{MixAlgorithm::SaturatingSum};
    int32_t volume_{kMaxMixVolume};
    double adaptiveGain_{1.0};
};

} // namespace fluxrtc::audio
