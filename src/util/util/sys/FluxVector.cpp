//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//

#include <internal/util/sys/FluxVector.h>
#include <internal/util/sys/FluxMath.h>

#include <cstdlib>
#include <cstring>

namespace fluxrtc {

// ---------------------------------------------------------------------------
// StringList
// ---------------------------------------------------------------------------

void StringList::grow(int32_t minCapacity) {
    int32_t nextCap = capacity_ == 0 ? 8 : capacity_ * 2;
    if (nextCap < minCapacity) {
        nextCap = minCapacity;
    }
    auto** nextData = static_cast<char**>(
        std::calloc(static_cast<size_t>(nextCap), sizeof(char*)));
    if (nextData == nullptr) {
        return;
    }
    if (data_ != nullptr && size_ > 0) {
        std::memcpy(nextData, data_, static_cast<size_t>(size_) * sizeof(char*));
    }
    std::free(data_);
    data_ = nextData;
    capacity_ = nextCap;
}

void StringList::reserve(int32_t minCapacity) {
    if (minCapacity <= capacity_) {
        return;
    }
    grow(minCapacity);
}

void StringList::push(std::string_view value) {
    if (size_ >= capacity_) {
        grow(size_ + 1);
    }
    if (data_ == nullptr) {
        return;
    }
    auto* copy = static_cast<char*>(std::calloc(value.size() + 1, 1));
    if (copy == nullptr) {
        return;
    }
    if (!value.empty()) {
        std::memcpy(copy, value.data(), value.size());
    }
    copy[value.size()] = '\0';
    data_[size_++] = copy;
}

void StringList::push(const char* value) {
    if (value == nullptr) {
        return;
    }
    push(std::string_view(value));
}

void StringList::clear() noexcept {
    if (data_ != nullptr) {
        for (int32_t i = 0; i < size_; ++i) {
            std::free(data_[i]);
            data_[i] = nullptr;
        }
    }
    size_ = 0;
}

void StringList::destroy() noexcept {
    clear();
    std::free(data_);
    data_ = nullptr;
    capacity_ = 0;
}

// ---------------------------------------------------------------------------
// SortedUint16List
// ---------------------------------------------------------------------------

void SortedUint16List::reserve(uint32_t minCapacity) {
    if (minCapacity <= capacity_) {
        return;
    }
    uint32_t nextCap = capacity_ == 0 ? 64u : capacity_ * 2u;
    if (nextCap < minCapacity) {
        nextCap = minCapacity;
    }
    auto* nextData = static_cast<uint16_t*>(
        std::calloc(nextCap, sizeof(uint16_t)));
    if (nextData == nullptr) {
        return;
    }
    if (data_ != nullptr && size_ > 0) {
        std::memcpy(nextData, data_, static_cast<size_t>(size_) * sizeof(uint16_t));
    }
    std::free(data_);
    data_ = nextData;
    capacity_ = nextCap;
}

void SortedUint16List::insert(uint16_t value) {
    if (capacity_ == 0 || size_ + 1 >= capacity_) {
        reserve(capacity_ + 64u);
    }
    if (data_ == nullptr) {
        return;
    }
    fluxrtc::math::insertSortedUint16(data_, value, &size_);
}

void SortedUint16List::trimThrough(uint32_t lastIndex) noexcept {
    if (size_ == 0 || data_ == nullptr) {
        return;
    }
    if (lastIndex + 1 >= size_) {
        size_ = 0;
        return;
    }
    const uint32_t remaining = size_ - lastIndex - 1;
    std::memmove(data_, data_ + (lastIndex + 1),
                 static_cast<size_t>(remaining) * sizeof(uint16_t));
    size_ = remaining;
}

void SortedUint16List::destroy() noexcept {
    std::free(data_);
    data_ = nullptr;
    size_ = 0;
    capacity_ = 0;
}

}  // namespace fluxrtc
