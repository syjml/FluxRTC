//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//

#include <internal/util/buffer/FluxBuffer.h>

#include <cstring>

namespace fluxrtc {

// ---------------------------------------------------------------------------
// Writes
// ---------------------------------------------------------------------------

void ByteBuffer::writeU8(uint8_t value) noexcept {
    if (!require(1)) {
        return;
    }
    *head_++ = static_cast<char>(value);
}

void ByteBuffer::writeBe16(uint16_t value) noexcept {
    if (!require(2)) {
        return;
    }
    *head_++ = static_cast<char>((value >> 8) & 0xFFu);
    *head_++ = static_cast<char>(value & 0xFFu);
}

void ByteBuffer::writeLe16(uint16_t value) noexcept {
    if (!require(2)) {
        return;
    }
    *head_++ = static_cast<char>(value & 0xFFu);
    *head_++ = static_cast<char>((value >> 8) & 0xFFu);
}

void ByteBuffer::writeBe24(uint32_t value) noexcept {
    if (!require(3)) {
        return;
    }
    *head_++ = static_cast<char>((value >> 16) & 0xFFu);
    *head_++ = static_cast<char>((value >> 8) & 0xFFu);
    *head_++ = static_cast<char>(value & 0xFFu);
}

void ByteBuffer::writeLe24(uint32_t value) noexcept {
    if (!require(3)) {
        return;
    }
    *head_++ = static_cast<char>(value & 0xFFu);
    *head_++ = static_cast<char>((value >> 8) & 0xFFu);
    *head_++ = static_cast<char>((value >> 16) & 0xFFu);
}

void ByteBuffer::writeBe32(uint32_t value) noexcept {
    if (!require(4)) {
        return;
    }
    *head_++ = static_cast<char>((value >> 24) & 0xFFu);
    *head_++ = static_cast<char>((value >> 16) & 0xFFu);
    *head_++ = static_cast<char>((value >> 8) & 0xFFu);
    *head_++ = static_cast<char>(value & 0xFFu);
}

void ByteBuffer::writeLe32(uint32_t value) noexcept {
    if (!require(4)) {
        return;
    }
    *head_++ = static_cast<char>(value & 0xFFu);
    *head_++ = static_cast<char>((value >> 8) & 0xFFu);
    *head_++ = static_cast<char>((value >> 16) & 0xFFu);
    *head_++ = static_cast<char>((value >> 24) & 0xFFu);
}

void ByteBuffer::writeBe64(uint64_t value) noexcept {
    if (!require(8)) {
        return;
    }
    for (int shift = 56; shift >= 0; shift -= 8) {
        *head_++ = static_cast<char>((value >> shift) & 0xFFu);
    }
}

void ByteBuffer::writeLe64(uint64_t value) noexcept {
    if (!require(8)) {
        return;
    }
    for (int shift = 0; shift <= 56; shift += 8) {
        *head_++ = static_cast<char>((value >> shift) & 0xFFu);
    }
}

void ByteBuffer::writeBytes(const void* src, int32_t count) noexcept {
    if (src == nullptr || count <= 0 || !require(count)) {
        return;
    }
    std::memcpy(head_, src, static_cast<size_t>(count));
    head_ += count;
}

void ByteBuffer::writeString(std::string_view text) noexcept {
    if (text.empty()) {
        return;
    }
    writeBytes(text.data(), static_cast<int32_t>(text.size()));
}

void ByteBuffer::writeString(const char* text) noexcept {
    if (text == nullptr) {
        return;
    }
    writeString(std::string_view(text));
}

// ---------------------------------------------------------------------------
// Reads
// ---------------------------------------------------------------------------

uint8_t ByteBuffer::readU8() noexcept {
    if (!require(1)) {
        return 0;
    }
    return static_cast<uint8_t>(*head_++);
}

uint16_t ByteBuffer::readBe16() noexcept {
    if (!require(2)) {
        return 0;
    }
    const uint16_t b0 = static_cast<uint8_t>(*head_++);
    const uint16_t b1 = static_cast<uint8_t>(*head_++);
    return static_cast<uint16_t>((b0 << 8) | b1);
}

uint16_t ByteBuffer::readLe16() noexcept {
    if (!require(2)) {
        return 0;
    }
    const uint16_t b0 = static_cast<uint8_t>(*head_++);
    const uint16_t b1 = static_cast<uint8_t>(*head_++);
    return static_cast<uint16_t>(b0 | (b1 << 8));
}

uint32_t ByteBuffer::readBe24() noexcept {
    if (!require(3)) {
        return 0;
    }
    const uint32_t b0 = static_cast<uint8_t>(*head_++);
    const uint32_t b1 = static_cast<uint8_t>(*head_++);
    const uint32_t b2 = static_cast<uint8_t>(*head_++);
    return (b0 << 16) | (b1 << 8) | b2;
}

uint32_t ByteBuffer::readLe24() noexcept {
    if (!require(3)) {
        return 0;
    }
    const uint32_t b0 = static_cast<uint8_t>(*head_++);
    const uint32_t b1 = static_cast<uint8_t>(*head_++);
    const uint32_t b2 = static_cast<uint8_t>(*head_++);
    return b0 | (b1 << 8) | (b2 << 16);
}

uint32_t ByteBuffer::readBe32() noexcept {
    if (!require(4)) {
        return 0;
    }
    const uint32_t b0 = static_cast<uint8_t>(*head_++);
    const uint32_t b1 = static_cast<uint8_t>(*head_++);
    const uint32_t b2 = static_cast<uint8_t>(*head_++);
    const uint32_t b3 = static_cast<uint8_t>(*head_++);
    return (b0 << 24) | (b1 << 16) | (b2 << 8) | b3;
}

uint32_t ByteBuffer::readLe32() noexcept {
    if (!require(4)) {
        return 0;
    }
    const uint32_t b0 = static_cast<uint8_t>(*head_++);
    const uint32_t b1 = static_cast<uint8_t>(*head_++);
    const uint32_t b2 = static_cast<uint8_t>(*head_++);
    const uint32_t b3 = static_cast<uint8_t>(*head_++);
    return b0 | (b1 << 8) | (b2 << 16) | (b3 << 24);
}

uint64_t ByteBuffer::readBe64() noexcept {
    if (!require(8)) {
        return 0;
    }
    uint64_t value = 0;
    for (int i = 0; i < 8; ++i) {
        value = (value << 8) | static_cast<uint8_t>(*head_++);
    }
    return value;
}

uint64_t ByteBuffer::readLe64() noexcept {
    if (!require(8)) {
        return 0;
    }
    uint64_t value = 0;
    for (int shift = 0; shift <= 56; shift += 8) {
        value |= static_cast<uint64_t>(static_cast<uint8_t>(*head_++)) << shift;
    }
    return value;
}

void ByteBuffer::readBytes(void* dst, int32_t count) noexcept {
    if (dst == nullptr || count <= 0 || !require(count)) {
        return;
    }
    std::memcpy(dst, head_, static_cast<size_t>(count));
    head_ += count;
}

std::string ByteBuffer::readString(int32_t length) {
    if (length <= 0 || !require(length)) {
        return {};
    }
    std::string out(head_, static_cast<size_t>(length));
    head_ += length;
    return out;
}

}  // namespace fluxrtc
