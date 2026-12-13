//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
// Public header hygiene test: this translation unit is compiled with only
// include/ on the include path. If any public header pulls in an internal
// header (src/internal/**) or relies on internal macros, this fails to build.
//
#include <fluxrtc/fluxrtc.hpp>

#include <cstdint>
#include <iostream>
#include <vector>

int main() {
    const std::vector<uint8_t> annexB = {0x00, 0x00, 0x00, 0x01, 0x67, 0x42, 0x00, 0x1F,
                                         0x00, 0x00, 0x01, 0x68, 0xCE, 0x3C, 0x80};
    size_t count = 0;
    for (const auto& nalu : fluxrtc::AnnexBScanner(annexB)) {
        (void)nalu;
        ++count;
    }
    if (count != 2) {
        std::cerr << "[FAIL] expected 2 NAL units, got " << count << "\n";
        return 1;
    }

    fluxrtc::PeerConfig cfg;
    cfg.video.codec = fluxrtc::VideoCodec::H265;
    (void)cfg;

    std::cout << "[PASS] public headers are self-contained\n";
    return 0;
}
