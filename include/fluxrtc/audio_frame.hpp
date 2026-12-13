//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#pragma once

#include <fluxrtc/types.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace fluxrtc {

// ---------------------------------------------------------------------------
// Uncompressed Raw PCM Audio Sample Formats & Views
// ---------------------------------------------------------------------------
enum class AudioSampleFormat : int32_t {
    Unknown       = 0,
    S16           = 1, // Interleaved signed 16-bit PCM (L, R, L, R, ...)
    Float32       = 2, // Interleaved 32-bit IEEE float PCM [-1.0, 1.0]
    S16Planar     = 3, // Planar signed 16-bit PCM (data[ch] holds channel ch)
    Float32Planar = 4  // Planar 32-bit float PCM (data[ch] holds channel ch)
};

[[nodiscard]] constexpr int32_t audioBytesPerSample(AudioSampleFormat fmt) noexcept {
    switch (fmt) {
        case AudioSampleFormat::S16:
        case AudioSampleFormat::S16Planar:
            return 2;
        case AudioSampleFormat::Float32:
        case AudioSampleFormat::Float32Planar:
            return 4;
        case AudioSampleFormat::Unknown:
        default:
            return 0;
    }
}

[[nodiscard]] constexpr bool isAudioPlanar(AudioSampleFormat fmt) noexcept {
    return fmt == AudioSampleFormat::S16Planar || fmt == AudioSampleFormat::Float32Planar;
}

/// Non-owning read-only view of uncompressed PCM audio samples.
struct RawAudioFrameView {
    std::array<const uint8_t*, 4> data{};
    int32_t sampleRate{48000};
    int32_t channels{2};
    int32_t samplesPerChannel{0};
    AudioSampleFormat format{AudioSampleFormat::S16};
    int64_t pts{0};

    [[nodiscard]] bool isValid() const noexcept {
        if (sampleRate <= 0 || channels <= 0 || channels > 4 || samplesPerChannel <= 0) {
            return false;
        }
        if (audioBytesPerSample(format) <= 0) {
            return false;
        }
        const int32_t planes = isAudioPlanar(format) ? channels : 1;
        for (int32_t i = 0; i < planes; ++i) {
            if (data[static_cast<size_t>(i)] == nullptr) {
                return false;
            }
        }
        return true;
    }

    [[nodiscard]] static RawAudioFrameView fromInterleavedS16(std::span<const int16_t> samples,
                                                              int32_t sampleRate,
                                                              int32_t channels,
                                                              int64_t pts = 0) noexcept {
        RawAudioFrameView view{};
        if (channels <= 0 || samples.empty()) {
            return view;
        }
        view.data[0] = reinterpret_cast<const uint8_t*>(samples.data());
        view.sampleRate = sampleRate;
        view.channels = channels;
        view.samplesPerChannel = static_cast<int32_t>(samples.size()) / channels;
        view.format = AudioSampleFormat::S16;
        view.pts = pts;
        return view;
    }

    [[nodiscard]] static RawAudioFrameView fromInterleavedFloat(std::span<const float> samples,
                                                                int32_t sampleRate,
                                                                int32_t channels,
                                                                int64_t pts = 0) noexcept {
        RawAudioFrameView view{};
        if (channels <= 0 || samples.empty()) {
            return view;
        }
        view.data[0] = reinterpret_cast<const uint8_t*>(samples.data());
        view.sampleRate = sampleRate;
        view.channels = channels;
        view.samplesPerChannel = static_cast<int32_t>(samples.size()) / channels;
        view.format = AudioSampleFormat::Float32;
        view.pts = pts;
        return view;
    }
};

/// RAII owning buffer for interleaved raw PCM audio frames.
class RawAudioFrame {
public:
    RawAudioFrame() = default;

    [[nodiscard]] static RawAudioFrame create(AudioSampleFormat format,
                                              int32_t sampleRate,
                                              int32_t channels,
                                              int32_t samplesPerChannel,
                                              int64_t pts = 0) {
        RawAudioFrame frame;
        frame.allocate(format, sampleRate, channels, samplesPerChannel, pts);
        return frame;
    }

    bool allocate(AudioSampleFormat format,
                  int32_t sampleRate,
                  int32_t channels,
                  int32_t samplesPerChannel,
                  int64_t pts = 0) {
        const int32_t bps = audioBytesPerSample(format);
        if (bps <= 0 || isAudioPlanar(format) || sampleRate <= 0 ||
            channels <= 0 || channels > 4 || samplesPerChannel <= 0) {
            reset();
            return false;
        }
        const size_t totalBytes = static_cast<size_t>(samplesPerChannel) *
                                  static_cast<size_t>(channels) *
                                  static_cast<size_t>(bps);
        storage_.assign(totalBytes, 0);
        format_ = format;
        sampleRate_ = sampleRate;
        channels_ = channels;
        samplesPerChannel_ = samplesPerChannel;
        pts_ = pts;
        return true;
    }

    void reset() noexcept {
        storage_.clear();
        format_ = AudioSampleFormat::Unknown;
        sampleRate_ = 0;
        channels_ = 0;
        samplesPerChannel_ = 0;
        pts_ = 0;
    }

    [[nodiscard]] bool empty() const noexcept { return storage_.empty(); }
    [[nodiscard]] AudioSampleFormat format() const noexcept { return format_; }
    [[nodiscard]] int32_t sampleRate() const noexcept { return sampleRate_; }
    [[nodiscard]] int32_t channels() const noexcept { return channels_; }
    [[nodiscard]] int32_t samplesPerChannel() const noexcept { return samplesPerChannel_; }
    [[nodiscard]] int64_t pts() const noexcept { return pts_; }
    void setPts(int64_t pts) noexcept { pts_ = pts; }

    [[nodiscard]] std::span<const uint8_t> bytes() const noexcept { return storage_; }
    [[nodiscard]] std::span<uint8_t> mutableBytes() noexcept { return storage_; }

    [[nodiscard]] std::span<const int16_t> asS16() const noexcept {
        if (format_ != AudioSampleFormat::S16) return {};
        return {reinterpret_cast<const int16_t*>(storage_.data()), storage_.size() / sizeof(int16_t)};
    }

    [[nodiscard]] std::span<int16_t> mutableS16() noexcept {
        if (format_ != AudioSampleFormat::S16) return {};
        return {reinterpret_cast<int16_t*>(storage_.data()), storage_.size() / sizeof(int16_t)};
    }

    [[nodiscard]] std::span<const float> asFloat() const noexcept {
        if (format_ != AudioSampleFormat::Float32) return {};
        return {reinterpret_cast<const float*>(storage_.data()), storage_.size() / sizeof(float)};
    }

    [[nodiscard]] std::span<float> mutableFloat() noexcept {
        if (format_ != AudioSampleFormat::Float32) return {};
        return {reinterpret_cast<float*>(storage_.data()), storage_.size() / sizeof(float)};
    }

    [[nodiscard]] RawAudioFrameView view() const noexcept {
        RawAudioFrameView v{};
        if (empty()) return v;
        v.data[0] = storage_.data();
        v.sampleRate = sampleRate_;
        v.channels = channels_;
        v.samplesPerChannel = samplesPerChannel_;
        v.format = format_;
        v.pts = pts_;
        return v;
    }

private:
    std::vector<uint8_t> storage_{};
    AudioSampleFormat format_{AudioSampleFormat::Unknown};
    int32_t sampleRate_{0};
    int32_t channels_{0};
    int32_t samplesPerChannel_{0};
    int64_t pts_{0};
};

} // namespace fluxrtc
