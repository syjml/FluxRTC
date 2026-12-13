//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#include <internal/util/buffer/FluxByteRingBuffer.h>

#include <cstring>

namespace fluxrtc {

ByteRingBuffer::ByteRingBuffer(size_t capacityBytes)
    : buffer_(capacityBytes) {}

bool ByteRingBuffer::write(std::span<const uint8_t> data) {
    if (data.empty()) {
        return false;
    }

    std::lock_guard<std::mutex> lock(mutex_);
    if (data.size() > buffer_.size() - size_) {
        return false;
    }

    if (readPos_ + size_ + data.size() > buffer_.size()) {
        if (size_ > 0 && readPos_ > 0) {
            std::memmove(buffer_.data(), buffer_.data() + readPos_, size_);
        }
        readPos_ = 0;
    }

    std::memcpy(buffer_.data() + readPos_ + size_, data.data(), data.size());
    size_ += data.size();
    return true;
}

bool ByteRingBuffer::read(std::span<uint8_t> out) {
    if (out.empty()) {
        return false;
    }

    std::lock_guard<std::mutex> lock(mutex_);
    if (out.size() > size_) {
        return false;
    }

    std::memcpy(out.data(), buffer_.data() + readPos_, out.size());
    size_ -= out.size();
    if (size_ == 0) {
        readPos_ = 0;
    } else {
        readPos_ += out.size();
    }
    return true;
}

void ByteRingBuffer::clear() {
    std::lock_guard<std::mutex> lock(mutex_);
    readPos_ = 0;
    size_ = 0;
}

size_t ByteRingBuffer::size() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return size_;
}

} // namespace fluxrtc
