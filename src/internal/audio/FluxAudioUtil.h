//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#pragma once

#include <internal/audio/FluxResample.h>
#include <internal/util/fluxavinfo.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace fluxrtc::audio {

/// Converts mono 16-bit PCM to interleaved stereo by duplicating each sample.
/// @return Number of frames converted.
inline size_t monoToStereo(std::span<const int16_t> mono, std::span<int16_t> stereo) noexcept {
    const size_t frames = std::min(mono.size(), stereo.size() / 2);
    for (size_t i = 0; i < frames; ++i) {
        const int16_t sample = mono[i];
        stereo[2 * i] = sample;
        stereo[2 * i + 1] = sample;
    }
    return frames;
}

/// Downmixes interleaved stereo 16-bit PCM to mono by averaging left and right channels.
/// @return Number of frames converted.
inline size_t stereoToMono(std::span<const int16_t> stereo, std::span<int16_t> mono) noexcept {
    const size_t frames = std::min(stereo.size() / 2, mono.size());
    for (size_t i = 0; i < frames; ++i) {
        const int32_t sum = static_cast<int32_t>(stereo[2 * i]) + static_cast<int32_t>(stereo[2 * i + 1]);
        mono[i] = static_cast<int16_t>(sum >> 1);
    }
    return frames;
}

/// Stateful audio format converter combining channel conversion (mono<->stereo)
/// and SpeexDSP sample-rate resampling with RAII-managed scratch buffers.
class AudioResampler {
public:
    AudioResampler() = default;
    ~AudioResampler() = default;

    AudioResampler(const AudioResampler&) = delete;
    AudioResampler& operator=(const AudioResampler&) = delete;
    AudioResampler(AudioResampler&&) noexcept = default;
    AudioResampler& operator=(AudioResampler&&) noexcept = default;

    /// Configures input and output sample rates, channel counts, and frame duration.
    void configure(int32_t inSampleRate, int32_t inChannels,
                   int32_t outSampleRate, int32_t outChannels,
                   int32_t frameDurationMs = 20);

    /// Updates input audio format and recomputes internal parameters.
    void setInputFormat(int32_t sampleRate, int32_t channels);

    /// Updates output audio format and recomputes internal parameters.
    void setOutputFormat(int32_t sampleRate, int32_t channels);

    /// Resamples and/or converts channel layout of @p frame in-place (pointing payload to internal buffer if transformed).
    /// @return Flux_Ok on success, or an error code.
    int32_t resample(FluxFrame& frame);

    [[nodiscard]] int32_t inputSampleRate() const noexcept { return inSampleRate_; }
    [[nodiscard]] int32_t outputSampleRate() const noexcept { return outSampleRate_; }
    [[nodiscard]] int32_t inputChannels() const noexcept { return inChannels_; }
    [[nodiscard]] int32_t outputChannels() const noexcept { return outChannels_; }
    [[nodiscard]] int32_t inputFrames() const noexcept { return inFrames_; }
    [[nodiscard]] int32_t outputFrames() const noexcept { return outFrames_; }
    [[nodiscard]] int32_t inputFrameBytes() const noexcept { return inBytes_; }
    [[nodiscard]] int32_t outputFrameBytes() const noexcept { return outBytes_; }
    [[nodiscard]] bool needsTransform() const noexcept { return needsTransform_; }

private:
    void updateParameters();
    void ensureTransformReady();

    int32_t inSampleRate_{48000};
    int32_t outSampleRate_{48000};
    int32_t inChannels_{2};
    int32_t outChannels_{2};
    int32_t frameDurationMs_{20};

    int32_t inFrames_{0};
    int32_t outFrames_{0};
    int32_t inBytes_{0};
    int32_t outBytes_{0};

    bool needsTransform_{false};
    bool initialized_{false};

    SpeexResampler resampler_;
    std::vector<int16_t> channelBuf_;
    std::vector<int16_t> outBuf_;
};

} // namespace fluxrtc::audio
