//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#pragma once

#include <fluxrtc/audio_frame.hpp>
#include <fluxrtc/export.hpp>
#include <fluxrtc/types.hpp>

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace fluxrtc {

// ---------------------------------------------------------------------------
// Audio Encoder / Decoder Configuration & Encoded Packet
// ---------------------------------------------------------------------------
struct AudioEncoderConfig {
    AudioCodec codec{AudioCodec::Opus};
    int32_t sampleRate{48000};
    int32_t channels{2};
    int32_t bitrateBps{64'000};
    int32_t frameDurationMs{20}; // 20 ms -> 960 samples/channel @ 48 kHz
    bool enableFec{true};
    /// Optional explicit FFmpeg encoder name (e.g. "libopus").
    std::string preferredEncoderName{};
};

struct EncodedAudioPacket {
    std::vector<uint8_t> data{};
    int64_t pts{0};
    AudioCodec codec{AudioCodec::Opus};

    [[nodiscard]] AudioFrameView asFrameView(int32_t uid = 0) const noexcept {
        return AudioFrameView{
            .data = data,
            .pts = pts,
            .codec = codec,
            .uid = uid,
        };
    }
};

struct AudioDecoderConfig {
    AudioCodec codec{AudioCodec::Opus};
    int32_t outputSampleRate{48000};
    int32_t outputChannels{2};
    AudioSampleFormat outputFormat{AudioSampleFormat::S16};
    /// Optional explicit FFmpeg decoder name.
    std::string preferredDecoderName{};
};

// ---------------------------------------------------------------------------
// Modern C++20 FFmpeg-Backed Audio Encoder (PCM -> Opus / G.711 / AAC)
// Automatically resamples input PCM and buffers arbitrary chunk sizes into
// exact codec frame boundaries.
// ---------------------------------------------------------------------------
class FLUX_API AudioEncoder {
public:
    AudioEncoder();
    ~AudioEncoder();

    AudioEncoder(const AudioEncoder&) = delete;
    AudioEncoder& operator=(const AudioEncoder&) = delete;
    AudioEncoder(AudioEncoder&&) noexcept;
    AudioEncoder& operator=(AudioEncoder&&) noexcept;

    [[nodiscard]] Status open(const AudioEncoderConfig& config);
    void close() noexcept;

    [[nodiscard]] bool isOpen() const noexcept;
    [[nodiscard]] std::string_view activeCodecName() const noexcept;
    [[nodiscard]] int32_t frameSamples() const noexcept;
    [[nodiscard]] const AudioEncoderConfig& config() const noexcept;

    /// Accepts arbitrary-length PCM (auto-resampled to encoder rate/channels/format)
    /// and appends any produced encoded packets to `outPackets`.
    [[nodiscard]] Status encode(const RawAudioFrameView& pcm,
                                std::vector<EncodedAudioPacket>& outPackets);

    /// Flushes remaining buffered samples and delayed encoder packets.
    [[nodiscard]] Status flush(std::vector<EncodedAudioPacket>& outPackets);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// ---------------------------------------------------------------------------
// Modern C++20 FFmpeg-Backed Audio Decoder (Opus / G.711 / AAC -> PCM)
// ---------------------------------------------------------------------------
class FLUX_API AudioDecoder {
public:
    AudioDecoder();
    ~AudioDecoder();

    AudioDecoder(const AudioDecoder&) = delete;
    AudioDecoder& operator=(const AudioDecoder&) = delete;
    AudioDecoder(AudioDecoder&&) noexcept;
    AudioDecoder& operator=(AudioDecoder&&) noexcept;

    [[nodiscard]] Status open(const AudioDecoderConfig& config);
    void close() noexcept;

    [[nodiscard]] bool isOpen() const noexcept;
    [[nodiscard]] std::string_view activeCodecName() const noexcept;
    [[nodiscard]] const AudioDecoderConfig& config() const noexcept;

    /// Decodes an encoded audio packet (compatible with PeerCallbacks::onAudio)
    /// and appends resampled PCM frames to `outFrames`.
    [[nodiscard]] Status decode(const AudioFrameView& packet,
                                std::vector<RawAudioFrame>& outFrames);

    /// Flushes buffered frames from the decoder.
    [[nodiscard]] Status flush(std::vector<RawAudioFrame>& outFrames);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace fluxrtc
