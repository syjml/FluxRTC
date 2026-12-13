//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
// Unit tests for the example AccessUnitReader (Annex-B elementary stream -> pictures).
//
#include "common/AccessUnitReader.hpp"

#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <vector>

#define FLUX_CHECK(cond)                                                                 \
    do {                                                                                 \
        if (!(cond)) {                                                                   \
            std::cerr << "[FAIL] " << __FILE__ << ":" << __LINE__ << ": " #cond << "\n"; \
            std::abort();                                                                \
        }                                                                                \
    } while (0)

namespace {

using fluxrtc::VideoCodec;
using fluxrtc::examples::AccessUnitReader;

void append(std::vector<uint8_t>& out, std::initializer_list<uint8_t> nalu, bool fourByte = true) {
    if (fourByte) out.push_back(0x00);
    out.insert(out.end(), {0x00, 0x00, 0x01});
    out.insert(out.end(), nalu);
}

void testH264() {
    std::vector<uint8_t> es;
    // Picture 0: AUD, SPS, PPS, SEI, IDR split into 2 slices (2nd slice first_mb != 0)
    append(es, {0x09, 0xF0});
    append(es, {0x67, 0x42, 0x00, 0x1F});
    append(es, {0x68, 0xCE, 0x3C, 0x80});
    append(es, {0x06, 0x05, 0x01, 0xAA});
    append(es, {0x65, 0x88, 0x11});        // first_mb_in_slice = 0  (bit '1')
    append(es, {0x65, 0x40, 0x22}, false); // first_mb_in_slice = 1  (bits '010'), 3-byte start code
    // Picture 1: P slice
    append(es, {0x41, 0x9A, 0x33});
    // Picture 2: SEI then 2-slice P picture
    append(es, {0x06, 0x05, 0x01, 0xBB});
    append(es, {0x41, 0x9A, 0x44});
    append(es, {0x41, 0x30, 0x55});
    // Picture 3: SPS/PPS repeat + IDR
    append(es, {0x67, 0x42, 0x00, 0x1F});
    append(es, {0x68, 0xCE, 0x3C, 0x80});
    append(es, {0x65, 0x88, 0x66});

    AccessUnitReader reader(es, VideoCodec::H264);
    FLUX_CHECK(reader.size() == 4);
    FLUX_CHECK(reader.keyframeCount() == 2);
    FLUX_CHECK(reader.at(0).isKeyframe && !reader.at(1).isKeyframe && !reader.at(2).isKeyframe && reader.at(3).isKeyframe);

    // Units are contiguous and cover the whole stream exactly.
    size_t totalBytes = 0;
    for (size_t i = 0; i < reader.size(); ++i) totalBytes += reader.at(i).data.size();
    FLUX_CHECK(totalBytes == es.size());

    // Picture 0 holds AUD..second slice: 6 NAL units
    size_t nalus = 0;
    for ([[maybe_unused]] const auto& n : fluxrtc::AnnexBScanner(reader.at(0).data)) ++nalus;
    FLUX_CHECK(nalus == 6);

    FLUX_CHECK(reader.nextKeyframe(1) == 3u);
    FLUX_CHECK(reader.nextKeyframe(4 % reader.size()) == 0u);
    std::cout << "[PASS] testH264\n";
}

void testH265() {
    std::vector<uint8_t> es;
    // Picture 0: VPS, SPS, PPS, prefix SEI, IDR_W_RADL (2 slice segments), suffix SEI
    append(es, {0x40, 0x01, 0x0C});
    append(es, {0x42, 0x01, 0x01});
    append(es, {0x44, 0x01, 0xC0});
    append(es, {0x4E, 0x01, 0x05});
    append(es, {0x26, 0x01, 0xAF, 0x11}); // first_slice_segment_in_pic_flag = 1
    append(es, {0x26, 0x01, 0x20, 0x22}); // = 0 (same picture)
    append(es, {0x50, 0x01, 0x05});       // suffix SEI stays with picture 0
    // Picture 1: TRAIL_R
    append(es, {0x02, 0x01, 0xD0, 0x33});
    // Picture 2: AUD + TRAIL_R
    append(es, {0x46, 0x01, 0x50});
    append(es, {0x02, 0x01, 0xD0, 0x44});

    AccessUnitReader reader(es, VideoCodec::H265);
    FLUX_CHECK(reader.size() == 3);
    FLUX_CHECK(reader.keyframeCount() == 1);
    size_t nalus = 0;
    for ([[maybe_unused]] const auto& n : fluxrtc::AnnexBScanner(reader.at(0).data)) ++nalus;
    FLUX_CHECK(nalus == 7);
    std::cout << "[PASS] testH265\n";
}

void testCodecGuess() {
    using fluxrtc::examples::guessCodecFromPath;
    FLUX_CHECK(guessCodecFromPath("a.h264") == VideoCodec::H264);
    FLUX_CHECK(guessCodecFromPath("a.H265") == VideoCodec::H265);
    FLUX_CHECK(guessCodecFromPath("dir/b.hevc") == VideoCodec::H265);
    FLUX_CHECK(!AccessUnitReader::open("/nonexistent/file.h264", VideoCodec::H264).has_value());
    std::cout << "[PASS] testCodecGuess\n";
}

} // namespace

int main() {
    testH264();
    testH265();
    testCodecGuess();
    std::cout << "All AccessUnitReader tests PASSED!\n";
    return 0;
}
