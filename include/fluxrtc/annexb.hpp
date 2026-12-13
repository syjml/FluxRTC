//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
// Pure C++20 zero-allocation Annex-B (H.264 / H.265) NALU scanner and utilities.
// Supports mixed 3-byte (00 00 01) and 4-byte (00 00 00 01) start codes.
//
#pragma once

#include <fluxrtc/types.hpp>

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace fluxrtc {

struct NaluView {
    std::span<const uint8_t> payload{}; // Raw NALU bytes (excluding start code)
    size_t startCodePos{0};             // Byte offset of start code in input buffer
    size_t startCodeLen{0};             // 3 (00 00 01) or 4 (00 00 00 01)

    [[nodiscard]] constexpr uint8_t h264Type() const noexcept {
        return payload.empty() ? 0 : static_cast<uint8_t>(payload[0] & 0x1Fu);
    }

    [[nodiscard]] constexpr uint8_t h265Type() const noexcept {
        return payload.size() < 2 ? 0 : static_cast<uint8_t>((payload[0] >> 1) & 0x3Fu);
    }

    [[nodiscard]] constexpr bool isKeyframe(VideoCodec codec) const noexcept {
        if (codec == VideoCodec::H264) {
            return h264Type() == 5u; // IDR
        }
        if (codec == VideoCodec::H265) {
            const uint8_t t = h265Type();
            return t >= 16u && t <= 21u; // BLA..CRA
        }
        return false;
    }

    [[nodiscard]] constexpr bool isParameterSet(VideoCodec codec) const noexcept {
        if (codec == VideoCodec::H264) {
            const uint8_t t = h264Type();
            return t == 7u || t == 8u; // SPS / PPS
        }
        if (codec == VideoCodec::H265) {
            const uint8_t t = h265Type();
            return t == 32u || t == 33u || t == 34u; // VPS / SPS / PPS
        }
        return false;
    }

    [[nodiscard]] constexpr bool isSei(VideoCodec codec) const noexcept {
        if (codec == VideoCodec::H264) {
            return h264Type() == 6u;
        }
        if (codec == VideoCodec::H265) {
            const uint8_t t = h265Type();
            return t == 39u || t == 40u; // Prefix / Suffix SEI
        }
        return false;
    }

    [[nodiscard]] constexpr bool isVcl(VideoCodec codec) const noexcept {
        if (codec == VideoCodec::H264) {
            const uint8_t t = h264Type();
            return t >= 1u && t <= 5u;
        }
        if (codec == VideoCodec::H265) {
            return payload.size() >= 2 && h265Type() <= 31u;
        }
        return false;
    }
};

struct StartCodeMatch {
    size_t pos{0};
    size_t len{0}; // 0 means not found; otherwise 3 or 4

    [[nodiscard]] constexpr bool found() const noexcept { return len != 0; }
};

[[nodiscard]] constexpr StartCodeMatch findAnnexBStartCode(std::span<const uint8_t> data, size_t from = 0) noexcept {
    if (data.size() < 3 || from > data.size() - 3) {
        return {};
    }
    for (size_t i = from; i + 3 <= data.size(); ++i) {
        if (data[i] == 0x00 && data[i + 1] == 0x00) {
            if (i + 4 <= data.size() && data[i + 2] == 0x00 && data[i + 3] == 0x01) {
                return {i, 4};
            }
            if (data[i + 2] == 0x01) {
                return {i, 3};
            }
        }
    }
    return {};
}

// Range-compatible zero-allocation Annex-B NALU scanner.
// Usage:
//   for (const auto& nalu : fluxrtc::AnnexBScanner(annexBBytes)) { ... }
class AnnexBScanner {
public:
    class Iterator {
    public:
        using value_type = NaluView;
        using difference_type = std::ptrdiff_t;

        constexpr Iterator() noexcept = default;
        constexpr Iterator(std::span<const uint8_t> data, size_t cursor) noexcept
            : data_(data), cursor_(cursor) {
            advance();
        }

        [[nodiscard]] constexpr const NaluView& operator*() const noexcept { return current_; }
        [[nodiscard]] constexpr const NaluView* operator->() const noexcept { return &current_; }

        constexpr Iterator& operator++() noexcept {
            advance();
            return *this;
        }

        constexpr Iterator operator++(int) noexcept {
            Iterator tmp = *this;
            advance();
            return tmp;
        }

        [[nodiscard]] constexpr bool operator==(const Iterator& other) const noexcept {
            return atEnd_ && other.atEnd_;
        }

    private:
        constexpr void advance() noexcept {
            while (cursor_ < data_.size()) {
                const auto sc = findAnnexBStartCode(data_, cursor_);
                if (!sc.found()) {
                    cursor_ = data_.size();
                    atEnd_ = true;
                    return;
                }
                const size_t naluStart = sc.pos + sc.len;
                if (naluStart >= data_.size()) {
                    cursor_ = data_.size();
                    atEnd_ = true;
                    return;
                }
                const auto nextSc = findAnnexBStartCode(data_, naluStart);
                const size_t naluEnd = nextSc.found() ? nextSc.pos : data_.size();
                cursor_ = naluEnd;
                if (naluEnd > naluStart) {
                    current_ = NaluView{
                        data_.subspan(naluStart, naluEnd - naluStart),
                        sc.pos,
                        sc.len,
                    };
                    atEnd_ = false;
                    return;
                }
            }
            atEnd_ = true;
        }

        std::span<const uint8_t> data_{};
        size_t cursor_{0};
        NaluView current_{};
        bool atEnd_{true};
    };

    constexpr explicit AnnexBScanner(std::span<const uint8_t> annexB) noexcept
        : data_(annexB) {}

    [[nodiscard]] constexpr Iterator begin() const noexcept { return Iterator(data_, 0); }
    [[nodiscard]] constexpr Iterator end() const noexcept { return Iterator(); }

    [[nodiscard]] bool next(NaluView& out) noexcept {
        while (cursor_ < data_.size()) {
            const auto sc = findAnnexBStartCode(data_, cursor_);
            if (!sc.found()) {
                cursor_ = data_.size();
                return false;
            }
            const size_t naluStart = sc.pos + sc.len;
            if (naluStart >= data_.size()) {
                cursor_ = data_.size();
                return false;
            }
            const auto nextSc = findAnnexBStartCode(data_, naluStart);
            const size_t naluEnd = nextSc.found() ? nextSc.pos : data_.size();
            cursor_ = naluEnd;
            if (naluEnd > naluStart) {
                out = NaluView{data_.subspan(naluStart, naluEnd - naluStart), sc.pos, sc.len};
                return true;
            }
        }
        return false;
    }

    [[nodiscard]] std::vector<NaluView> collectAll() const {
        std::vector<NaluView> result;
        for (const auto& nalu : *this) {
            result.push_back(nalu);
        }
        return result;
    }

    constexpr void reset() noexcept { cursor_ = 0; }

private:
    std::span<const uint8_t> data_;
    size_t cursor_{0};
};

struct ParameterSets {
    std::vector<uint8_t> vps;
    std::vector<uint8_t> sps;
    std::vector<uint8_t> pps;

    [[nodiscard]] bool ready(VideoCodec codec) const noexcept {
        if (codec == VideoCodec::H264) {
            return !sps.empty() && !pps.empty();
        }
        if (codec == VideoCodec::H265) {
            return !vps.empty() && !sps.empty() && !pps.empty();
        }
        return false;
    }
};

[[nodiscard]] inline ParameterSets extractParameterSets(VideoCodec codec, std::span<const uint8_t> annexB) {
    ParameterSets ps;
    for (const auto& nalu : AnnexBScanner(annexB)) {
        if (codec == VideoCodec::H264) {
            const uint8_t t = nalu.h264Type();
            if (t == 7u && ps.sps.empty()) ps.sps.assign(nalu.payload.begin(), nalu.payload.end());
            else if (t == 8u && ps.pps.empty()) ps.pps.assign(nalu.payload.begin(), nalu.payload.end());
        } else if (codec == VideoCodec::H265) {
            const uint8_t t = nalu.h265Type();
            if (t == 32u && ps.vps.empty()) ps.vps.assign(nalu.payload.begin(), nalu.payload.end());
            else if (t == 33u && ps.sps.empty()) ps.sps.assign(nalu.payload.begin(), nalu.payload.end());
            else if (t == 34u && ps.pps.empty()) ps.pps.assign(nalu.payload.begin(), nalu.payload.end());
        }
    }
    return ps;
}

// Re-packs any Annex-B stream (mixed 3/4-byte start codes) into uniform 4-byte 00 00 00 01 Annex-B.
[[nodiscard]] inline std::vector<uint8_t> normalizeAnnexB4(std::span<const uint8_t> annexB) {
    std::vector<uint8_t> out;
    out.reserve(annexB.size() + 16);
    for (const auto& nalu : AnnexBScanner(annexB)) {
        out.insert(out.end(), {0x00, 0x00, 0x00, 0x01});
        out.insert(out.end(), nalu.payload.begin(), nalu.payload.end());
    }
    return out;
}

} // namespace fluxrtc
