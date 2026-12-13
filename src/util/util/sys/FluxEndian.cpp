//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#include <internal/util/sys/FluxEndian.h>

#include <cstring>

namespace fluxrtc::endian {

char* putAmfString(char* dst, std::string_view text) {
    const auto len = static_cast<uint16_t>(text.size());
    dst = putBe16(dst, len);
    if (len > 0) {
        std::memcpy(dst, text.data(), len);
    }
    return dst + len;
}

char* putAmfDouble(char* dst, double value) {
    *dst++ = 0; // AMF Number type
    const auto* src = reinterpret_cast<const uint8_t*>(&value);
    auto* out = reinterpret_cast<uint8_t*>(dst);
    for (int i = 0; i < 8; ++i) {
        out[i] = src[7 - i];
    }
    return dst + 8;
}

} // namespace fluxrtc::endian
