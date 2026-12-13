//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//

#ifndef INCLUDE_FLUXUTIL_SYS_FLUXVECTOR_H_
#define INCLUDE_FLUXUTIL_SYS_FLUXVECTOR_H_

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <span>
#include <string_view>
#include <type_traits>

namespace fluxrtc {

// Zero-initialization-safe, trivially copyable dynamic array for internal
// structs that may still be allocated via calloc/memset or nested inside
// another Vector<T>. Call destroy() when releasing ownership.
template <typename T>
class Vector {
    static_assert(std::is_trivially_copyable_v<T>,
                  "fluxrtc::Vector<T> requires a trivially copyable element type");

public:
    void reserve(int32_t minCapacity) {
        if (minCapacity <= capacity_) {
            return;
        }
        grow(minCapacity);
    }

    T& push(const T& value) {
        T copy = value;
        if (size_ >= capacity_) {
            grow(size_ + 1);
        }
        data_[size_] = copy;
        return data_[size_++];
    }

    T& emplaceZero() {
        if (size_ >= capacity_) {
            grow(size_ + 1);
        }
        std::memset(static_cast<void*>(&data_[size_]), 0, sizeof(T));
        return data_[size_++];
    }

    void removeAt(int32_t index) noexcept {
        if (index < 0 || index >= size_) {
            return;
        }
        if (size_ == 1) {
            clear();
            return;
        }
        if (index + 1 < size_) {
            std::memmove(static_cast<void*>(data_ + index),
                         static_cast<const void*>(data_ + index + 1),
                         static_cast<size_t>(size_ - index - 1) * sizeof(T));
        }
        --size_;
    }

    void clear() noexcept {
        if (data_ != nullptr && capacity_ > 0) {
            std::memset(static_cast<void*>(data_), 0,
                        static_cast<size_t>(capacity_) * sizeof(T));
        }
        size_ = 0;
    }

    void destroy() noexcept {
        std::free(data_);
        data_ = nullptr;
        size_ = 0;
        capacity_ = 0;
    }

    void pushNonNull(T value)
        requires std::is_pointer_v<T>
    {
        if (value != nullptr) {
            push(value);
        }
    }

    void destroyAndFreeElements() noexcept
        requires std::is_pointer_v<T>
    {
        for (int32_t i = 0; i < size_; ++i) {
            std::free(data_[i]);
        }
        destroy();
    }

    [[nodiscard]] int32_t size() const noexcept { return size_; }
    [[nodiscard]] int32_t capacity() const noexcept { return capacity_; }
    [[nodiscard]] bool empty() const noexcept { return size_ == 0; }

    [[nodiscard]] T* data() noexcept { return data_; }
    [[nodiscard]] const T* data() const noexcept { return data_; }

    [[nodiscard]] T& operator[](int32_t index) noexcept { return data_[index]; }
    [[nodiscard]] const T& operator[](int32_t index) const noexcept { return data_[index]; }

    [[nodiscard]] T& front() noexcept { return data_[0]; }
    [[nodiscard]] const T& front() const noexcept { return data_[0]; }
    [[nodiscard]] T& back() noexcept { return data_[size_ - 1]; }
    [[nodiscard]] const T& back() const noexcept { return data_[size_ - 1]; }

    [[nodiscard]] T* begin() noexcept { return data_; }
    [[nodiscard]] T* end() noexcept { return data_ + size_; }
    [[nodiscard]] const T* begin() const noexcept { return data_; }
    [[nodiscard]] const T* end() const noexcept { return data_ + size_; }

    [[nodiscard]] std::span<T> span() noexcept {
        return {data_, static_cast<size_t>(size_)};
    }
    [[nodiscard]] std::span<const T> span() const noexcept {
        return {data_, static_cast<size_t>(size_)};
    }

private:
    void grow(int32_t minCapacity) {
        int32_t nextCap = capacity_ == 0 ? 8 : capacity_ * 2;
        if (nextCap < minCapacity) {
            nextCap = minCapacity;
        }
        auto* nextData = static_cast<T*>(
            std::calloc(static_cast<size_t>(nextCap), sizeof(T)));
        if (nextData == nullptr) {
            return;
        }
        if (data_ != nullptr && size_ > 0) {
            std::memcpy(static_cast<void*>(nextData),
                        static_cast<const void*>(data_),
                        static_cast<size_t>(size_) * sizeof(T));
        }
        std::free(data_);
        data_ = nextData;
        capacity_ = nextCap;
    }

    T* data_ = nullptr;
    int32_t size_ = 0;
    int32_t capacity_ = 0;
};

// Zero-initialization-safe list of heap-duplicated C strings.
class StringList {
public:
    void reserve(int32_t minCapacity);
    void push(std::string_view value);
    void push(const char* value);
    void clear() noexcept;
    void destroy() noexcept;

    [[nodiscard]] int32_t size() const noexcept { return size_; }
    [[nodiscard]] int32_t capacity() const noexcept { return capacity_; }
    [[nodiscard]] bool empty() const noexcept { return size_ == 0; }

    [[nodiscard]] char* operator[](int32_t index) noexcept { return data_[index]; }
    [[nodiscard]] const char* operator[](int32_t index) const noexcept { return data_[index]; }
    [[nodiscard]] std::string_view view(int32_t index) const noexcept {
        return data_[index] != nullptr ? std::string_view(data_[index]) : std::string_view{};
    }

    [[nodiscard]] char** begin() noexcept { return data_; }
    [[nodiscard]] char** end() noexcept { return data_ + size_; }
    [[nodiscard]] const char* const* begin() const noexcept { return data_; }
    [[nodiscard]] const char* const* end() const noexcept { return data_ + size_; }

private:
    void grow(int32_t minCapacity);

    char** data_ = nullptr;
    int32_t size_ = 0;
    int32_t capacity_ = 0;
};

// Zero-initialization-safe sorted uint16_t list (RTP/TWCC sequence numbers).
class SortedUint16List {
public:
    void reserve(uint32_t minCapacity);
    void insert(uint16_t value);
    void clear() noexcept { size_ = 0; }
    // Drops elements in [0, lastIndex] and shifts remaining elements to index 0.
    void trimThrough(uint32_t lastIndex) noexcept;
    void destroy() noexcept;

    [[nodiscard]] uint32_t size() const noexcept { return size_; }
    [[nodiscard]] uint32_t capacity() const noexcept { return capacity_; }
    [[nodiscard]] bool empty() const noexcept { return size_ == 0; }

    [[nodiscard]] uint16_t* data() noexcept { return data_; }
    [[nodiscard]] const uint16_t* data() const noexcept { return data_; }

    [[nodiscard]] uint16_t operator[](uint32_t index) const noexcept { return data_[index]; }

    [[nodiscard]] const uint16_t* begin() const noexcept { return data_; }
    [[nodiscard]] const uint16_t* end() const noexcept { return data_ + size_; }

    [[nodiscard]] std::span<const uint16_t> span() const noexcept {
        return {data_, size_};
    }

private:
    uint16_t* data_ = nullptr;
    uint32_t size_ = 0;
    uint32_t capacity_ = 0;
};

static_assert(std::is_trivially_copyable_v<Vector<int32_t>>);
static_assert(std::is_trivially_copyable_v<Vector<int32_t*>>);
static_assert(std::is_trivially_copyable_v<StringList>);
static_assert(std::is_trivially_copyable_v<SortedUint16List>);

}  // namespace fluxrtc

#endif /* INCLUDE_FLUXUTIL_SYS_FLUXVECTOR_H_ */
