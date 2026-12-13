//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#pragma once

#include <cstdint>
#include <string_view>

namespace fluxrtc::endian {

char* putAmfString(char* dst, std::string_view text);
char* putAmfDouble(char* dst, double value);

constexpr char* putByte(char* dst, uint8_t value) noexcept {
    dst[0] = static_cast<char>(value);
    return dst + 1;
}

constexpr char* putBe16(char* dst, uint16_t value) noexcept {
    dst[0] = static_cast<char>((value >> 8) & 0xFFu);
    dst[1] = static_cast<char>(value & 0xFFu);
    return dst + 2;
}

constexpr char* putBe24(char* dst, uint32_t value) noexcept {
    dst[0] = static_cast<char>((value >> 16) & 0xFFu);
    dst[1] = static_cast<char>((value >> 8) & 0xFFu);
    dst[2] = static_cast<char>(value & 0xFFu);
    return dst + 3;
}

constexpr char* putBe32(char* dst, uint32_t value) noexcept {
    dst[0] = static_cast<char>((value >> 24) & 0xFFu);
    dst[1] = static_cast<char>((value >> 16) & 0xFFu);
    dst[2] = static_cast<char>((value >> 8) & 0xFFu);
    dst[3] = static_cast<char>(value & 0xFFu);
    return dst + 4;
}

constexpr char* putBe64(char* dst, uint64_t value) noexcept {
    dst = putBe32(dst, static_cast<uint32_t>(value >> 32));
    dst = putBe32(dst, static_cast<uint32_t>(value & 0xFFFFFFFFu));
    return dst;
}

[[nodiscard]] constexpr uint16_t getBe16(const uint8_t* src) noexcept {
    return static_cast<uint16_t>((static_cast<uint16_t>(src[0]) << 8) |
                                 static_cast<uint16_t>(src[1]));
}

[[nodiscard]] constexpr uint32_t getBe32(const uint8_t* src) noexcept {
    return (static_cast<uint32_t>(src[0]) << 24) |
           (static_cast<uint32_t>(src[1]) << 16) |
           (static_cast<uint32_t>(src[2]) << 8) |
           static_cast<uint32_t>(src[3]);
}

} // namespace fluxrtc::endian
