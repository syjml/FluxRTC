//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#pragma once

#include <internal/util/fluxavinfo.h>

#include <cstddef>
#include <cstdint>
#include <mutex>
#include <vector>

namespace fluxrtc {

/// Thread-safe fixed-slot ring buffer for media frames (`FluxFrame`).
class FrameRingBuffer {
public:
    FrameRingBuffer() = default;
    FrameRingBuffer(size_t slotCount, size_t maxFrameBytes);
    ~FrameRingBuffer() = default;

    FrameRingBuffer(const FrameRingBuffer&) = delete;
    FrameRingBuffer& operator=(const FrameRingBuffer&) = delete;

    /// Allocates @p slotCount slots, each able to hold up to @p maxFrameBytes payload bytes.
    void init(size_t slotCount, size_t maxFrameBytes);

    /// Resets read/write indices and drops all queued frames.
    void reset();

    /// Pushes a copy of @p frame into the ring buffer. Returns false if full or frame exceeds slot capacity.
    bool push(const FluxFrame& frame);

    /// Pops the oldest frame, copying its payload into @p outFrame.payload. Returns false if empty.
    bool pop(FluxFrame& outFrame);

    /// Pops the oldest frame metadata into @p outFrame and returns a pointer to the internal slot payload.
    /// Returns nullptr if empty.
    uint8_t* popRef(FluxFrame& outFrame);

    /// Peeks the oldest frame pointer without popping, or nullptr if empty.
    [[nodiscard]] const FluxFrame* peek() const;

    /// Returns the PTS of the oldest queued frame, or 0 if empty.
    [[nodiscard]] int64_t nextTimestamp() const;

    [[nodiscard]] size_t size() const;
    [[nodiscard]] size_t capacity() const noexcept { return frames_.size(); }
    [[nodiscard]] bool empty() const { return size() == 0; }

    void setMediaType(int32_t mediaType) noexcept { mediaType_ = mediaType; }
    [[nodiscard]] int32_t mediaType() const noexcept { return mediaType_; }
    void setUid(int32_t uid) noexcept { uid_ = uid; }
    [[nodiscard]] int32_t uid() const noexcept { return uid_; }

private:
    mutable std::mutex mutex_;
    int32_t mediaType_{1};
    int32_t uid_{-1};
    size_t maxFrameBytes_{0};
    size_t putIndex_{0};
    size_t getIndex_{0};
    size_t size_{0};
    std::vector<uint8_t> storage_;
    std::vector<FluxFrame> frames_;
};

} // namespace fluxrtc
