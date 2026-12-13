//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#pragma once

#include <cstdint>
#include <memory>
#include <span>

namespace fluxrtc::audio {

/// Configuration for SpeexDSP audio preprocessing (ANS / AGC / VAD / dereverb).
struct PreProcessConfig {
    bool enableDenoise{true};
    int32_t noiseSuppressDb{-25};
    bool enableAgc{true};
    float agcLevel{24000.0f};
    bool enableDereverb{false};
    float dereverbDecay{0.0f};
    float dereverbLevel{0.0f};
    bool enableVad{false};
    int32_t vadProbStart{80};
    int32_t vadProbContinue{65};
};

/// RAII wrapper around SpeexDSP audio preprocessor (denoise, AGC, VAD).
class AudioPreProcessor {
public:
    AudioPreProcessor();
    ~AudioPreProcessor();

    AudioPreProcessor(const AudioPreProcessor&) = delete;
    AudioPreProcessor& operator=(const AudioPreProcessor&) = delete;
    AudioPreProcessor(AudioPreProcessor&&) noexcept;
    AudioPreProcessor& operator=(AudioPreProcessor&&) noexcept;

    /// Initializes (or reinitializes) the preprocessor with default settings.
    void init(int32_t frameSize, int32_t sampleRate, int32_t channels);

    /// Initializes (or reinitializes) the preprocessor with custom settings.
    void init(int32_t frameSize, int32_t sampleRate, int32_t channels, const PreProcessConfig& config);

    /// Runs in-place preprocessing on a frame of 16-bit PCM samples.
    void process(std::span<int16_t> pcm);

    /// Resets internal preprocessor state.
    void reset() noexcept;

    /// Releases the underlying SpeexDSP state.
    void close() noexcept;

    [[nodiscard]] bool isInitialized() const noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace fluxrtc::audio
