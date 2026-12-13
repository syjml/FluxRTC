//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#include <internal/audio/FluxAudioMix.h>

#include <algorithm>
#include <cmath>
#include <limits>

namespace fluxrtc::audio {

namespace {

inline constexpr int32_t kPcm16Max = std::numeric_limits<int16_t>::max(); //  32767
inline constexpr int32_t kPcm16Min = std::numeric_limits<int16_t>::min(); // -32768

[[nodiscard]] constexpr int16_t clampPcm16(int32_t sample) noexcept {
    return static_cast<int16_t>(std::clamp(sample, kPcm16Min, kPcm16Max));
}

[[nodiscard]] constexpr int32_t scaleSample(int16_t sample, int32_t volume) noexcept {
    if (volume == kMaxMixVolume) {
        return sample;
    }
    const int32_t clampedVol = std::clamp(volume, 0, kMaxMixVolume);
    return (static_cast<int32_t>(sample) * clampedVol) / kMaxMixVolume;
}

[[nodiscard]] constexpr int16_t readLe16(const uint8_t* ptr) noexcept {
    return static_cast<int16_t>(
        static_cast<uint16_t>(ptr[0]) | (static_cast<uint16_t>(ptr[1]) << 8));
}

constexpr void writeLe16(uint8_t* ptr, int16_t sample) noexcept {
    const auto u = static_cast<uint16_t>(sample);
    ptr[0] = static_cast<uint8_t>(u & 0xFFu);
    ptr[1] = static_cast<uint8_t>((u >> 8) & 0xFFu);
}

} // namespace

AudioMixer::AudioMixer(MixAlgorithm algorithm, int32_t volume) noexcept
    : algorithm_(algorithm),
      volume_(std::clamp(volume, 0, kMaxMixVolume)) {}

void AudioMixer::setVolume(int32_t volume) noexcept {
    volume_ = std::clamp(volume, 0, kMaxMixVolume);
}

int16_t AudioMixer::mixSample(int16_t dstSample, int16_t srcSample, int32_t volume) noexcept {
    const int32_t a = dstSample;
    const int32_t b = scaleSample(srcSample, volume);

    switch (algorithm_) {
        case MixAlgorithm::SaturatingSum:
            return clampPcm16(a + b);

        case MixAlgorithm::AdaptiveGain: {
            const double raw = static_cast<double>(a + b) * adaptiveGain_;
            int32_t out = static_cast<int32_t>(std::lround(raw));
            if (out > kPcm16Max) {
                adaptiveGain_ = static_cast<double>(kPcm16Max) / raw;
                out = kPcm16Max;
            } else if (out < kPcm16Min) {
                adaptiveGain_ = static_cast<double>(kPcm16Min) / raw;
                out = kPcm16Min;
            }
            if (adaptiveGain_ < 1.0) {
                adaptiveGain_ += (1.0 - adaptiveGain_) / 32.0;
            }
            return clampPcm16(out);
        }

        case MixAlgorithm::Average:
            return clampPcm16((a + b) / 2);

        case MixAlgorithm::SoftClip: {
            const int64_t prod = static_cast<int64_t>(a) * static_cast<int64_t>(b);
            const int32_t denom = (a < 0 && b < 0) ? -kPcm16Max : kPcm16Max;
            const int32_t out = static_cast<int32_t>(
                static_cast<int64_t>(a) + static_cast<int64_t>(b) - (prod / denom));
            return clampPcm16(out);
        }
    }
    return clampPcm16(a + b);
}

void AudioMixer::mix(std::span<int16_t> dst, std::span<const int16_t> src) noexcept {
    mix(dst, src, volume_);
}

void AudioMixer::mix(std::span<int16_t> dst, std::span<const int16_t> src, int32_t volumeOverride) noexcept {
    const size_t sampleCount = std::min(dst.size(), src.size());
    for (size_t i = 0; i < sampleCount; ++i) {
        dst[i] = mixSample(dst[i], src[i], volumeOverride);
    }
}

void AudioMixer::mixBytes(std::span<uint8_t> dst, std::span<const uint8_t> src) noexcept {
    mixBytes(dst, src, volume_);
}

void AudioMixer::mixBytes(std::span<uint8_t> dst, std::span<const uint8_t> src, int32_t volumeOverride) noexcept {
    const size_t sampleCount = std::min(dst.size(), src.size()) / 2;
    for (size_t i = 0; i < sampleCount; ++i) {
        const size_t offset = i * 2;
        const int16_t mixed = mixSample(
            readLe16(dst.data() + offset),
            readLe16(src.data() + offset),
            volumeOverride);
        writeLe16(dst.data() + offset, mixed);
    }
}

} // namespace fluxrtc::audio
