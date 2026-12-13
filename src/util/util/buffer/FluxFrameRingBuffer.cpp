//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#include <internal/util/buffer/FluxFrameRingBuffer.h>
#include <internal/util/fluxavinfotype.h>

#include <cstring>

namespace fluxrtc {

FrameRingBuffer::FrameRingBuffer(size_t slotCount, size_t maxFrameBytes) {
    init(slotCount, maxFrameBytes);
}

void FrameRingBuffer::init(size_t slotCount, size_t maxFrameBytes) {
    std::lock_guard<std::mutex> lock(mutex_);
    maxFrameBytes_ = maxFrameBytes;
    putIndex_ = 0;
    getIndex_ = 0;
    size_ = 0;

    storage_.assign(slotCount * maxFrameBytes, 0);
    frames_.assign(slotCount, FluxFrame{});
    for (size_t i = 0; i < slotCount; ++i) {
        frames_[i].payload = storage_.data() + i * maxFrameBytes;
    }
}

void FrameRingBuffer::reset() {
    std::lock_guard<std::mutex> lock(mutex_);
    putIndex_ = 0;
    getIndex_ = 0;
    size_ = 0;
}

bool FrameRingBuffer::push(const FluxFrame& frame) {
    if (frame.payload == nullptr || frame.nb < 0) {
        return false;
    }

    std::lock_guard<std::mutex> lock(mutex_);
    if (frames_.empty() || size_ >= frames_.size()) {
        return false;
    }
    if (static_cast<size_t>(frame.nb) > maxFrameBytes_) {
        return false;
    }

    FluxFrame& dst = frames_[putIndex_];
    dst.mediaType = frame.mediaType;
    dst.uid = frame.uid;
    dst.frametype = frame.frametype;
    dst.nb = frame.nb;
    dst.pts = frame.pts;
    dst.dts = frame.dts;
    if (frame.nb > 0) {
        std::memcpy(dst.payload, frame.payload, static_cast<size_t>(frame.nb));
    }

    putIndex_ = (putIndex_ + 1) % frames_.size();
    ++size_;
    return true;
}

bool FrameRingBuffer::pop(FluxFrame& outFrame) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (size_ == 0) {
        return false;
    }

    const FluxFrame& src = frames_[getIndex_];
    outFrame.mediaType = src.mediaType;
    outFrame.uid = src.uid;
    outFrame.frametype = src.frametype;
    outFrame.nb = src.nb;
    outFrame.pts = src.pts;
    outFrame.dts = src.dts;
    if (outFrame.payload != nullptr && src.nb > 0) {
        std::memcpy(outFrame.payload, src.payload, static_cast<size_t>(src.nb));
    }

    getIndex_ = (getIndex_ + 1) % frames_.size();
    --size_;
    return true;
}

uint8_t* FrameRingBuffer::popRef(FluxFrame& outFrame) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (size_ == 0) {
        return nullptr;
    }

    const FluxFrame& src = frames_[getIndex_];
    outFrame.mediaType = src.mediaType;
    outFrame.uid = src.uid;
    outFrame.frametype = src.frametype;
    outFrame.nb = src.nb;
    outFrame.pts = src.pts;
    outFrame.dts = src.dts;
    uint8_t* payload = src.payload;

    getIndex_ = (getIndex_ + 1) % frames_.size();
    --size_;
    return payload;
}

const FluxFrame* FrameRingBuffer::peek() const {
    std::lock_guard<std::mutex> lock(mutex_);
    if (size_ == 0) {
        return nullptr;
    }
    return &frames_[getIndex_];
}

int64_t FrameRingBuffer::nextTimestamp() const {
    std::lock_guard<std::mutex> lock(mutex_);
    if (size_ == 0) {
        return 0;
    }
    return frames_[getIndex_].pts;
}

size_t FrameRingBuffer::size() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return size_;
}

} // namespace fluxrtc
