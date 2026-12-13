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
#include <string>
#include <string_view>
#include <vector>

namespace fluxrtc {

// ---------------------------------------------------------------------------
// Audio Capture Source Types, Device Enumeration & Configuration
// ---------------------------------------------------------------------------
enum class AudioSourceType : int32_t {
    Microphone = 0, // Physical/virtual microphone via platform backend (avfoundation/dshow/pulse/alsa)
    FileOrUrl  = 1, // Local audio/media file or stream URL via FFmpeg avformat
    Synthetic  = 2  // Built-in continuous-phase sine wave generator (zero hardware required)
};

struct AudioDeviceInfo {
    std::string id{};
    std::string name{};
    bool isDefault{false};
};

struct AudioCaptureConfig {
    AudioSourceType sourceType{AudioSourceType::Microphone};
    /// Platform device index/identifier (empty = default microphone), or file path for FileOrUrl.
    std::string deviceId{};
    int32_t sampleRate{48000};
    int32_t channels{2};
    /// Duration per emitted callback frame in milliseconds (20 ms -> 960 samples @ 48 kHz).
    int32_t frameDurationMs{20};
    AudioSampleFormat outputFormat{AudioSampleFormat::S16};
    /// Optional explicit FFmpeg input format name (e.g. "avfoundation", "dshow", "pulse", "alsa").
    std::string inputFormatOverride{};
    /// Tone frequency in Hz when sourceType == AudioSourceType::Synthetic.
    double syntheticFrequencyHz{440.0};
    bool loopFile{true};
};

// ---------------------------------------------------------------------------
// Modern C++20 Audio Capture (Microphone / File / Synthetic -> RawAudioFrameView)
// Automatically resamples & buffers captured audio into exact `frameDurationMs` chunks.
// ---------------------------------------------------------------------------
class FLUX_API AudioCapture {
public:
    using FrameCallback = std::function<void(const RawAudioFrameView&)>;

    AudioCapture();
    ~AudioCapture();

    AudioCapture(const AudioCapture&) = delete;
    AudioCapture& operator=(const AudioCapture&) = delete;
    AudioCapture(AudioCapture&&) noexcept;
    AudioCapture& operator=(AudioCapture&&) noexcept;

    /// Enumerates available audio input devices (microphones) on the host.
    [[nodiscard]] static std::vector<AudioDeviceInfo> enumerateDevices();

    [[nodiscard]] Status open(const AudioCaptureConfig& config);
    [[nodiscard]] Status start(FrameCallback onFrame);
    void stop() noexcept;
    void close() noexcept;

    [[nodiscard]] bool isOpen() const noexcept;
    [[nodiscard]] bool isRunning() const noexcept;
    [[nodiscard]] std::string_view activeBackendName() const noexcept;
    [[nodiscard]] const AudioCaptureConfig& config() const noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace fluxrtc
