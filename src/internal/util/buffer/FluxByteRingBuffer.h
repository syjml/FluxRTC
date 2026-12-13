//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#pragma once

#include <cstddef>
#include <cstdint>
#include <mutex>
#include <span>
#include <vector>

namespace fluxrtc {

/// Thread-safe bounded byte FIFO buffer with RAII storage.
class ByteRingBuffer {
public:
    explicit ByteRingBuffer(size_t capacityBytes);
    ~ByteRingBuffer() = default;

    ByteRingBuffer(const ByteRingBuffer&) = delete;
    ByteRingBuffer& operator=(const ByteRingBuffer&) = delete;

    /// Appends @p data into the buffer. Returns false if there is insufficient free space or @p data is empty.
    [[nodiscard]] bool write(std::span<const uint8_t> data);

    /// Reads exactly @p out.size() bytes into @p out. Returns false if fewer bytes are available or @p out is empty.
    [[nodiscard]] bool read(std::span<uint8_t> out);

    /// Discards all buffered bytes.
    void clear();

    [[nodiscard]] size_t size() const;
    [[nodiscard]] size_t capacity() const noexcept { return buffer_.size(); }
    [[nodiscard]] bool empty() const { return size() == 0; }

private:
    mutable std::mutex mutex_;
    std::vector<uint8_t> buffer_;
    size_t readPos_{0};
    size_t size_{0};
};

} // namespace fluxrtc
