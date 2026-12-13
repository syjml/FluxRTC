//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#pragma once

#include <fluxrtc/audio_frame.hpp>
#include <fluxrtc/export.hpp>
#include <fluxrtc/types.hpp>

#include <cstdint>
#include <functional>
#include <memory>
#include <string_view>

namespace fluxrtc {

// ---------------------------------------------------------------------------
// Audio Playback Output Backend & Configuration
// ---------------------------------------------------------------------------
enum class AudioOutputBackend : int32_t {
    Default      = 0, // Native OS audio output (macOS AudioQueue; falls back to CallbackSink)
    CallbackSink = 1  // Timed software sink emitting rendered PCM via RenderCallback
};

struct AudioPlayerConfig {
    int32_t sampleRate{48000};
    int32_t channels{2};
    int32_t frameDurationMs{20}; // 20 ms -> 960 samples/channel @ 48 kHz
    int32_t maxBufferMs{200};    // Low-latency cap; oldest audio is trimmed if exceeded
    AudioSampleFormat format{AudioSampleFormat::S16};
    AudioOutputBackend backend{AudioOutputBackend::Default};
    float volume{1.0f};          // Linear gain in [0.0, 2.0]
    bool muted{false};
};

// ---------------------------------------------------------------------------
// Modern C++20 Audio Player (RawAudioFrameView -> OS Speaker / Timed Sink)
// Automatically resamples incoming PCM, applies volume/mute with saturation
// clamping, pads underruns with silence, and bounds latency to maxBufferMs.
// ---------------------------------------------------------------------------
class FLUX_API AudioPlayer {
public:
    using RenderCallback = std::function<void(const RawAudioFrameView&)>;

    AudioPlayer();
    ~AudioPlayer();

    AudioPlayer(const AudioPlayer&) = delete;
    AudioPlayer& operator=(const AudioPlayer&) = delete;
    AudioPlayer(AudioPlayer&&) noexcept;
    AudioPlayer& operator=(AudioPlayer&&) noexcept;

    [[nodiscard]] Status open(const AudioPlayerConfig& config, RenderCallback onRender = {});
    [[nodiscard]] Status start();
    void stop() noexcept;
    void close() noexcept;

    /// Pushes decoded PCM audio (any supported rate/channels/format) into the playback queue.
    [[nodiscard]] Status push(const RawAudioFrameView& pcm);
    void clear() noexcept;

    void setVolume(float volume) noexcept;
    [[nodiscard]] float volume() const noexcept;

    void setMuted(bool muted) noexcept;
    [[nodiscard]] bool isMuted() const noexcept;

    [[nodiscard]] int32_t bufferedMs() const noexcept;
    [[nodiscard]] bool isOpen() const noexcept;
    [[nodiscard]] bool isPlaying() const noexcept;
    [[nodiscard]] std::string_view activeBackendName() const noexcept;
    [[nodiscard]] const AudioPlayerConfig& config() const noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace fluxrtc
