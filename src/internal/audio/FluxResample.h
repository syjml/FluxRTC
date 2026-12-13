//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>

namespace fluxrtc::audio {

/// RAII wrapper around SpeexDSP audio resampler.
/// Keeps SpeexDSP headers completely hidden behind Pimpl.
class SpeexResampler {
public:
    SpeexResampler();
    ~SpeexResampler();

    SpeexResampler(const SpeexResampler&) = delete;
    SpeexResampler& operator=(const SpeexResampler&) = delete;
    SpeexResampler(SpeexResampler&&) noexcept;
    SpeexResampler& operator=(SpeexResampler&&) noexcept;

    /// Initializes (or reinitializes) the resampler for interleaved 16-bit PCM.
    void init(int32_t channels, int32_t inSampleRate, int32_t outSampleRate, int32_t quality = 10);

    /// Resamples interleaved 16-bit PCM samples.
    /// @param input  Input samples (size = inFrames * channels).
    /// @param output Destination buffer (size = maxOutFrames * channels).
    /// @return Number of output frames per channel written to @p output.
    size_t process(std::span<const int16_t> input, std::span<int16_t> output);

    /// Releases the underlying resampler state.
    void close() noexcept;

    [[nodiscard]] bool isInitialized() const noexcept;
    [[nodiscard]] int32_t channels() const noexcept;
    [[nodiscard]] int32_t inputSampleRate() const noexcept;
    [[nodiscard]] int32_t outputSampleRate() const noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace fluxrtc::audio
