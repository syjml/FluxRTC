//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#pragma once

#include <internal/util/buffer/FluxFrameRingBuffer.h>

#include <cstddef>
#include <cstdint>

namespace fluxrtc {

/// Specialized ring buffer for encoded video frames (`FLUX_VIDEO_ENCODE_BUFFER_LEN` per slot).
class EncodedVideoBuffer {
public:
    explicit EncodedVideoBuffer(size_t cacheSlots = 5)
        : buffer_(cacheSlots, FLUX_VIDEO_ENCODE_BUFFER_LEN) {}

    ~EncodedVideoBuffer() = default;

    EncodedVideoBuffer(const EncodedVideoBuffer&) = delete;
    EncodedVideoBuffer& operator=(const EncodedVideoBuffer&) = delete;

    bool push(const FluxFrame& frame) { return buffer_.push(frame); }
    bool pop(FluxFrame& outFrame) { return buffer_.pop(outFrame); }
    uint8_t* popRef(FluxFrame& outFrame) { return buffer_.popRef(outFrame); }
    void reset() { buffer_.reset(); }

    [[nodiscard]] size_t size() const { return buffer_.size(); }
    [[nodiscard]] bool empty() const { return buffer_.empty(); }

private:
    FrameRingBuffer buffer_;
};

} // namespace fluxrtc
