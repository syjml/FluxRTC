//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#include <internal/util/sys/FluxMath.h>

#include <cstring>
#include <random>

namespace fluxrtc::math {

namespace {

int32_t findInsertIndex(const uint16_t* array, uint16_t value, int32_t count) noexcept {
    int32_t low = 0;
    int32_t high = count - 1;

    while (low <= high) {
        const int32_t mid = low + (high - low) / 2;
        if (value == array[mid]) {
            return -1;
        }
        if (rtpSeqDistance(value, array[mid]) > 0) {
            high = mid - 1;
        } else if (rtpSeqDistance(array[mid], value) > 0) {
            low = mid + 1;
        } else {
            return mid;
        }
    }
    return low;
}

} // namespace

uint64_t randomU64() {
    thread_local std::mt19937_64 engine{std::random_device{}()};
    return engine();
}

int32_t insertSortedUint16(uint16_t* array, uint16_t value, uint32_t* length) {
    if (array == nullptr || length == nullptr) {
        return 1;
    }

    const int32_t count = static_cast<int32_t>(*length);
    if (count == 0) {
        array[0] = value;
        *length = 1;
        return Flux_Ok;
    }

    if (rtpSeqDistance(array[count - 1], value) > 0) {
        array[count] = value;
        *length = static_cast<uint32_t>(count + 1);
        return Flux_Ok;
    }

    const int32_t index = findInsertIndex(array, value, count);
    if (index == -1) {
        return 1;
    }

    std::memmove(array + index + 1,
                 array + index,
                 sizeof(uint16_t) * static_cast<size_t>(count - index));
    array[index] = value;
    *length = static_cast<uint32_t>(count + 1);
    return Flux_Ok;
}

} // namespace fluxrtc::math
