//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
// RAII C++20 media RTP packetizer & pacer (Pimpl, zero legacy C macro leakage).
// Useful for 1-to-N broadcasting where one encoded frame is packetized once and
// fanned out to multiple PeerConnection instances.
//
#pragma once

#include <fluxrtc/export.hpp>
#include <fluxrtc/types.hpp>

#include <cstdint>
#include <memory>
#include <span>

namespace fluxrtc {

namespace detail {
struct PacketBatch;
} // namespace detail

// Immutable, reference-counted snapshot of RTP packets generated for a single encoded frame.
// Safe to pass to multiple PeerConnection instances sequentially or concurrently across threads,
// and remains valid even after the originating MediaPacer is destroyed.
struct FLUX_API PacketizedMedia {
    std::shared_ptr<const detail::PacketBatch> batch;

    [[nodiscard]] explicit operator bool() const noexcept { return static_cast<bool>(batch); }
    [[nodiscard]] size_t packetCount() const noexcept;
};

class FLUX_API MediaPacer {
public:
    MediaPacer();
    ~MediaPacer();

    MediaPacer(const MediaPacer&) = delete;
    MediaPacer& operator=(const MediaPacer&) = delete;
    MediaPacer(MediaPacer&&) noexcept;
    MediaPacer& operator=(MediaPacer&&) noexcept;

    Status initVideo(VideoCodec codec, int32_t packetCapacity = 1024);
    Status initAudio(AudioCodec codec, int32_t sampleRate = 48000, int32_t channels = 2);

    void reset();
    void resetVideoTime();
    void resetAudioTime();

    // Accepts standard Annex-B H.264/H.265 frames (3/4-byte start codes, I/P agnostic).
    // Preserves SEI, caches standalone VPS/SPS/PPS without advancing video clock,
    // supports multi-slice frames with RFC-compliant RTP marker bits, and never mutates input.
    [[nodiscard]] PacketizedMedia packetizeVideo(std::span<const uint8_t> annexBFrame, int64_t ptsUs);
    [[nodiscard]] PacketizedMedia packetizeAudio(std::span<const uint8_t> encodedAudio, int64_t ptsUs);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace fluxrtc
