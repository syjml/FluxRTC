//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#pragma once

#include <cstdint>
#include <memory>
#include <span>

namespace fluxrtc::audio {

/// RAII wrapper around SpeexDSP Acoustic Echo Canceller (AEC) and residual echo suppressor.
class EchoCanceller {
public:
    EchoCanceller();
    ~EchoCanceller();

    EchoCanceller(const EchoCanceller&) = delete;
    EchoCanceller& operator=(const EchoCanceller&) = delete;
    EchoCanceller(EchoCanceller&&) noexcept;
    EchoCanceller& operator=(EchoCanceller&&) noexcept;

    /// Initializes the AEC filter and coupled residual-echo preprocessor.
    /// @param sampleRate  Audio sample rate in Hz (e.g., 16000 or 48000).
    /// @param channels    Number of audio channels.
    /// @param frameSize   Samples per channel per frame (e.g., 320 for 20 ms at 16 kHz).
    /// @param echoPathMs  Tail length in milliseconds (e.g., 200).
    void init(int32_t sampleRate, int32_t channels, int32_t frameSize, int32_t echoPathMs);

    /// Synchronous echo cancellation when mic and speaker frames are paired.
    void cancelEcho(std::span<const int16_t> micInput,
                    std::span<const int16_t> speakerRef,
                    std::span<int16_t> output);

    /// Asynchronous capture path: feeds microphone input and writes echo-cancelled audio to @p output.
    void processCapture(std::span<const int16_t> micInput, std::span<int16_t> output);

    /// Asynchronous playback path: feeds far-end speaker reference audio.
    void processPlayback(std::span<const int16_t> speakerRef);

    /// Runs residual echo suppression and noise reduction in-place on @p pcm.
    void preprocess(std::span<int16_t> pcm);

    /// Resets the adaptive echo cancellation filter state.
    void reset() noexcept;

    /// Releases underlying SpeexDSP states.
    void close() noexcept;

    [[nodiscard]] bool isInitialized() const noexcept;
    [[nodiscard]] int32_t frameSize() const noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace fluxrtc::audio
