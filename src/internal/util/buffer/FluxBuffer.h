//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//

#ifndef FluxBuffer_FLUXRTCUTIL_H_
#define FluxBuffer_FLUXRTCUTIL_H_

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>

namespace fluxrtc {

// Non-owning sequential binary reader/writer over a caller-provided byte buffer.
// Supports big-endian (network byte order) and little-endian encoding without
// assuming host endianness, and guards against null pointers / out-of-bounds access.
class ByteBuffer {
public:
    ByteBuffer() noexcept = default;
    ByteBuffer(char* data, int32_t size) noexcept
        : head_(data), data_(data), size_(size > 0 ? size : 0) {}
    ByteBuffer(uint8_t* data, int32_t size) noexcept
        : head_(reinterpret_cast<char*>(data)),
          data_(reinterpret_cast<char*>(data)),
          size_(size > 0 ? size : 0) {}

    void reset(char* data, int32_t size) noexcept {
        head_ = data_ = data;
        size_ = size > 0 ? size : 0;
    }

    void reset(uint8_t* data, int32_t size) noexcept {
        reset(reinterpret_cast<char*>(data), size);
    }

    [[nodiscard]] char* data() noexcept { return data_; }
    [[nodiscard]] const char* data() const noexcept { return data_; }
    [[nodiscard]] char* head() noexcept { return head_; }
    [[nodiscard]] const char* head() const noexcept { return head_; }
    [[nodiscard]] int32_t capacity() const noexcept { return size_; }

    [[nodiscard]] int32_t pos() const noexcept {
        return (data_ != nullptr && head_ != nullptr)
                   ? static_cast<int32_t>(head_ - data_)
                   : 0;
    }

    [[nodiscard]] int32_t left() const noexcept {
        return size_ - pos();
    }

    [[nodiscard]] bool empty() const noexcept {
        return data_ == nullptr || head_ == nullptr || head_ >= data_ + size_;
    }

    [[nodiscard]] bool require(int32_t requiredSize) const noexcept {
        return requiredSize >= 0 && requiredSize <= left();
    }

    void skip(int32_t count) noexcept {
        if (head_ != nullptr) {
            head_ += count;
        }
    }

    void trimBack(int32_t trailingBytes) noexcept {
        if (trailingBytes <= 0) {
            return;
        }
        size_ = (trailingBytes < size_) ? (size_ - trailingBytes) : 0;
    }

    [[nodiscard]] std::span<uint8_t> writtenSpan() noexcept {
        return {reinterpret_cast<uint8_t*>(data_), static_cast<size_t>(pos())};
    }

    [[nodiscard]] std::span<const uint8_t> remainingSpan() const noexcept {
        const int32_t rem = left();
        return {reinterpret_cast<const uint8_t*>(head_),
                rem > 0 ? static_cast<size_t>(rem) : 0u};
    }

    // Write helpers (big-endian by default, explicit Le* for little-endian).
    void writeU8(uint8_t value) noexcept;
    void writeBe16(uint16_t value) noexcept;
    void writeLe16(uint16_t value) noexcept;
    void writeBe24(uint32_t value) noexcept;
    void writeLe24(uint32_t value) noexcept;
    void writeBe32(uint32_t value) noexcept;
    void writeLe32(uint32_t value) noexcept;
    void writeBe64(uint64_t value) noexcept;
    void writeLe64(uint64_t value) noexcept;
    void writeBytes(const void* src, int32_t count) noexcept;
    void writeString(std::string_view text) noexcept;
    void writeString(const char* text) noexcept;

    // Read helpers (big-endian by default, explicit Le* for little-endian).
    [[nodiscard]] uint8_t readU8() noexcept;
    [[nodiscard]] uint16_t readBe16() noexcept;
    [[nodiscard]] uint16_t readLe16() noexcept;
    [[nodiscard]] uint32_t readBe24() noexcept;
    [[nodiscard]] uint32_t readLe24() noexcept;
    [[nodiscard]] uint32_t readBe32() noexcept;
    [[nodiscard]] uint32_t readLe32() noexcept;
    [[nodiscard]] uint64_t readBe64() noexcept;
    [[nodiscard]] uint64_t readLe64() noexcept;
    void readBytes(void* dst, int32_t count) noexcept;
    [[nodiscard]] std::string readString(int32_t length);

private:
    char* head_ = nullptr;
    char* data_ = nullptr;
    int32_t size_ = 0;
};

static_assert(std::is_trivially_copyable_v<ByteBuffer>);

}  // namespace fluxrtc

#endif
