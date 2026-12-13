//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
// Splits a raw Annex-B elementary stream (.h264 / .h265 file) into access units
// (one complete picture each, including its VPS/SPS/PPS/SEI) — exactly what an
// external encoder would hand to PeerConnection::sendVideo().
//
#pragma once

#include <fluxrtc/annexb.hpp>
#include <fluxrtc/types.hpp>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace fluxrtc::examples {

struct AccessUnit {
    std::span<const uint8_t> data; // Annex-B bytes of the whole picture (start codes included)
    bool isKeyframe{false};
};

class AccessUnitReader {
public:
    /// Loads the whole file into memory and indexes access-unit boundaries.
    [[nodiscard]] static std::optional<AccessUnitReader> open(const std::filesystem::path& path, VideoCodec codec);

    /// Indexes access units in an in-memory Annex-B buffer (copied).
    AccessUnitReader(std::vector<uint8_t> bytes, VideoCodec codec);

    [[nodiscard]] size_t size() const noexcept { return units_.size(); }
    [[nodiscard]] bool empty() const noexcept { return units_.empty(); }
    [[nodiscard]] AccessUnit at(size_t index) const;
    [[nodiscard]] size_t keyframeCount() const noexcept;

    /// Index of the next keyframe at or after @p from (wrapping around), if any.
    [[nodiscard]] std::optional<size_t> nextKeyframe(size_t from) const noexcept;

    [[nodiscard]] VideoCodec codec() const noexcept { return codec_; }

private:
    struct Range {
        size_t begin{0};
        size_t end{0};
        bool keyframe{false};
    };

    void index();

    std::vector<uint8_t> bytes_;
    VideoCodec codec_;
    std::vector<Range> units_;
};

/// Guesses the codec from the file extension (.h265/.hevc/.265 -> H265, otherwise H264).
[[nodiscard]] VideoCodec guessCodecFromPath(const std::filesystem::path& path) noexcept;

} // namespace fluxrtc::examples
