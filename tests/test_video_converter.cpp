//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
// Unit tests for FluxRTC public C++20 RawVideoFrame / VideoConverter API:
// pixel format conversions, RGB byte-order verification, padded strides,
// scaling across all formats (including YUY2 & RGB24), and non-square rotations.
//
#include <fluxrtc/video_converter.hpp>
#include <fluxrtc/video_frame.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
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

using namespace fluxrtc;

int absDiff(uint8_t a, uint8_t b) noexcept {
    return a > b ? static_cast<int>(a - b) : static_cast<int>(b - a);
}

// Fill a packed RGB/RGBA/BGR/BGRA/ARGB frame with a solid (r, g, b, a) color.
void fillSolidRgb(const MutableRawVideoFrameView& dst, uint8_t r, uint8_t g, uint8_t b, uint8_t a = 255) {
    for (int32_t y = 0; y < dst.height; ++y) {
        uint8_t* row = dst.data[0] + static_cast<size_t>(y) * static_cast<size_t>(dst.stride[0]);
        for (int32_t x = 0; x < dst.width; ++x) {
            switch (dst.format) {
                case PixelFormat::RGB24:
                    row[x * 3 + 0] = r;
                    row[x * 3 + 1] = g;
                    row[x * 3 + 2] = b;
                    break;
                case PixelFormat::BGR24:
                    row[x * 3 + 0] = b;
                    row[x * 3 + 1] = g;
                    row[x * 3 + 2] = r;
                    break;
                case PixelFormat::RGBA:
                    row[x * 4 + 0] = r;
                    row[x * 4 + 1] = g;
                    row[x * 4 + 2] = b;
                    row[x * 4 + 3] = a;
                    break;
                case PixelFormat::BGRA:
                    row[x * 4 + 0] = b;
                    row[x * 4 + 1] = g;
                    row[x * 4 + 2] = r;
                    row[x * 4 + 3] = a;
                    break;
                case PixelFormat::ARGB:
                    row[x * 4 + 0] = a;
                    row[x * 4 + 1] = r;
                    row[x * 4 + 2] = g;
                    row[x * 4 + 3] = b;
                    break;
                default:
                    FLUX_CHECK(false);
            }
        }
    }
}

void readRgbPixel(const RawVideoFrameView& view, int32_t x, int32_t y,
                  uint8_t& r, uint8_t& g, uint8_t& b, uint8_t& a) {
    const uint8_t* row = view.data[0] + static_cast<size_t>(y) * static_cast<size_t>(view.stride[0]);
    a = 255;
    switch (view.format) {
        case PixelFormat::RGB24:
            r = row[x * 3 + 0];
            g = row[x * 3 + 1];
            b = row[x * 3 + 2];
            break;
        case PixelFormat::BGR24:
            b = row[x * 3 + 0];
            g = row[x * 3 + 1];
            r = row[x * 3 + 2];
            break;
        case PixelFormat::RGBA:
            r = row[x * 4 + 0];
            g = row[x * 4 + 1];
            b = row[x * 4 + 2];
            a = row[x * 4 + 3];
            break;
        case PixelFormat::BGRA:
            b = row[x * 4 + 0];
            g = row[x * 4 + 1];
            r = row[x * 4 + 2];
            a = row[x * 4 + 3];
            break;
        case PixelFormat::ARGB:
            a = row[x * 4 + 0];
            r = row[x * 4 + 1];
            g = row[x * 4 + 2];
            b = row[x * 4 + 3];
            break;
        default:
            FLUX_CHECK(false);
    }
}

// ---------------------------------------------------------------------------
// 1. Frame metadata helpers & RawVideoFrame RAII lifecycle
// ---------------------------------------------------------------------------
void testFrameViewAndBufferHelpers() {
    FLUX_CHECK(pixelFormatName(PixelFormat::I420) == "I420");
    FLUX_CHECK(pixelFormatName(PixelFormat::NV12) == "NV12");
    FLUX_CHECK(pixelFormatName(PixelFormat::BGRA) == "BGRA");
    FLUX_CHECK(pixelFormatName(PixelFormat::Unknown) == "Unknown");

    FLUX_CHECK(pixelFormatPlaneCount(PixelFormat::I420) == 3);
    FLUX_CHECK(pixelFormatPlaneCount(PixelFormat::YV12) == 3);
    FLUX_CHECK(pixelFormatPlaneCount(PixelFormat::NV12) == 2);
    FLUX_CHECK(pixelFormatPlaneCount(PixelFormat::NV21) == 2);
    FLUX_CHECK(pixelFormatPlaneCount(PixelFormat::YUY2) == 1);
    FLUX_CHECK(pixelFormatPlaneCount(PixelFormat::RGB24) == 1);
    FLUX_CHECK(pixelFormatPlaneCount(PixelFormat::BGRA) == 1);
    FLUX_CHECK(pixelFormatPlaneCount(PixelFormat::Unknown) == 0);

    FLUX_CHECK(packedBytesPerPixel(PixelFormat::YUY2) == 2);
    FLUX_CHECK(packedBytesPerPixel(PixelFormat::RGB24) == 3);
    FLUX_CHECK(packedBytesPerPixel(PixelFormat::BGRA) == 4);
    FLUX_CHECK(packedBytesPerPixel(PixelFormat::I420) == 0);

    FLUX_CHECK(requiredFrameBytes(PixelFormat::I420, 16, 16) == 16 * 16 * 3 / 2);
    FLUX_CHECK(requiredFrameBytes(PixelFormat::NV12, 16, 16) == 16 * 16 * 3 / 2);
    FLUX_CHECK(requiredFrameBytes(PixelFormat::YUY2, 16, 16) == 16 * 16 * 2);
    FLUX_CHECK(requiredFrameBytes(PixelFormat::RGB24, 16, 16) == 16 * 16 * 3);
    FLUX_CHECK(requiredFrameBytes(PixelFormat::BGRA, 16, 16) == 16 * 16 * 4);
    // Odd dimensions round chroma up
    FLUX_CHECK(requiredFrameBytes(PixelFormat::I420, 15, 11) == 15 * 11 + 2 * 8 * 6);
    // Invalid dimensions return 0
    FLUX_CHECK(requiredFrameBytes(PixelFormat::I420, 0, 16) == 0);
    FLUX_CHECK(requiredFrameBytes(PixelFormat::I420, 16, -4) == 0);
    FLUX_CHECK(requiredFrameBytes(PixelFormat::Unknown, 16, 16) == 0);

    RawVideoFrame frame = RawVideoFrame::create(PixelFormat::I420, 32, 24, 12345);
    FLUX_CHECK(!frame.empty());
    FLUX_CHECK(frame.width() == 32 && frame.height() == 24);
    FLUX_CHECK(frame.pts() == 12345);
    FLUX_CHECK(frame.bytes().size() == 32 * 24 * 3 / 2);
    FLUX_CHECK(frame.view().isValid());
    FLUX_CHECK(frame.mutableView().isValid());

    frame.reset();
    FLUX_CHECK(frame.empty());
    FLUX_CHECK(!frame.view().isValid());
}

// ---------------------------------------------------------------------------
// 2. RGB byte-order precision across all 5 RGB formats + RGB <-> I420 <-> RGB
// ---------------------------------------------------------------------------
void testRgbChannelOrderAccuracy() {
    constexpr int32_t kW = 16;
    constexpr int32_t kH = 16;
    const PixelFormat rgbFormats[] = {
        PixelFormat::RGB24,
        PixelFormat::BGR24,
        PixelFormat::RGBA,
        PixelFormat::BGRA,
        PixelFormat::ARGB,
    };

    struct Color {
        uint8_t r;
        uint8_t g;
        uint8_t b;
    };
    const Color colors[] = {
        {240, 20, 30},   // strong Red
        {20, 235, 35},   // strong Green
        {25, 30, 245},   // strong Blue
    };

    for (const auto& c : colors) {
        // Every RGB format -> every other RGB format must be bit-exact on R, G, B
        for (PixelFormat srcFmt : rgbFormats) {
            RawVideoFrame src = RawVideoFrame::create(srcFmt, kW, kH);
            fillSolidRgb(src.mutableView(), c.r, c.g, c.b, 255);

            for (PixelFormat dstFmt : rgbFormats) {
                RawVideoFrame dst = RawVideoFrame::create(dstFmt, kW, kH);
                FLUX_CHECK(VideoConverter::convert(src.view(), dst.mutableView()).ok());

                uint8_t r = 0, g = 0, b = 0, a = 0;
                readRgbPixel(dst.view(), kW / 2, kH / 2, r, g, b, a);
                FLUX_CHECK(r == c.r && g == c.g && b == c.b);
            }

            // RGB -> I420 -> RGB roundtrip must preserve primary channels (no R/B swap)
            RawVideoFrame i420 = RawVideoFrame::create(PixelFormat::I420, kW, kH);
            FLUX_CHECK(VideoConverter::convert(src.view(), i420.mutableView()).ok());

            for (PixelFormat dstFmt : rgbFormats) {
                RawVideoFrame back = RawVideoFrame::create(dstFmt, kW, kH);
                FLUX_CHECK(VideoConverter::convert(i420.view(), back.mutableView()).ok());

                uint8_t r = 0, g = 0, b = 0, a = 0;
                readRgbPixel(back.view(), kW / 2, kH / 2, r, g, b, a);
                FLUX_CHECK(absDiff(r, c.r) <= 10);
                FLUX_CHECK(absDiff(g, c.g) <= 10);
                FLUX_CHECK(absDiff(b, c.b) <= 10);
            }
        }
    }
}

// ---------------------------------------------------------------------------
// 3. YUV matrix roundtrips (lossless 4:2:0 plane permutations + YUY2 + NV12/21)
// ---------------------------------------------------------------------------
void testYuvFormatMatrixRoundtrip() {
    constexpr int32_t kW = 32;
    constexpr int32_t kH = 24;

    RawVideoFrame origI420 = RawVideoFrame::create(PixelFormat::I420, kW, kH);
    auto v = origI420.mutableView();
    for (int32_t y = 0; y < kH; ++y) {
        for (int32_t x = 0; x < kW; ++x) {
            v.data[0][y * v.stride[0] + x] = static_cast<uint8_t>(16 + ((x * 5 + y * 3) % 210));
        }
    }
    for (int32_t y = 0; y < kH / 2; ++y) {
        for (int32_t x = 0; x < kW / 2; ++x) {
            v.data[1][y * v.stride[1] + x] = static_cast<uint8_t>(64 + x * 4);
            v.data[2][y * v.stride[2] + x] = static_cast<uint8_t>(192 - y * 5);
        }
    }

    // I420 -> {YV12, NV12, NV21} -> I420 must be 100% bit-exact
    const PixelFormat losslessFormats[] = {PixelFormat::YV12, PixelFormat::NV12, PixelFormat::NV21};
    for (PixelFormat midFmt : losslessFormats) {
        RawVideoFrame mid = RawVideoFrame::create(midFmt, kW, kH);
        RawVideoFrame back = RawVideoFrame::create(PixelFormat::I420, kW, kH);
        FLUX_CHECK(VideoConverter::convert(origI420.view(), mid.mutableView()).ok());
        FLUX_CHECK(VideoConverter::convert(mid.view(), back.mutableView()).ok());
        FLUX_CHECK(origI420.bytes().size() == back.bytes().size());
        FLUX_CHECK(std::memcmp(origI420.bytes().data(), back.bytes().data(), origI420.bytes().size()) == 0);
    }

    // I420 -> YUY2 -> NV12 -> I420
    RawVideoFrame yuy2 = RawVideoFrame::create(PixelFormat::YUY2, kW, kH);
    RawVideoFrame nv12 = RawVideoFrame::create(PixelFormat::NV12, kW, kH);
    RawVideoFrame backI420 = RawVideoFrame::create(PixelFormat::I420, kW, kH);
    FLUX_CHECK(VideoConverter::convert(origI420.view(), yuy2.mutableView()).ok());
    FLUX_CHECK(VideoConverter::convert(yuy2.view(), nv12.mutableView()).ok());
    FLUX_CHECK(VideoConverter::convert(nv12.view(), backI420.mutableView()).ok());
    for (size_t i = 0; i < origI420.bytes().size(); ++i) {
        FLUX_CHECK(absDiff(origI420.bytes()[i], backI420.bytes()[i]) <= 2);
    }

    // Direct NV12 -> RGBA / BGRA / RGB24 / BGR24 and BGRA -> NV12 / NV21
    RawVideoFrame bgra = RawVideoFrame::create(PixelFormat::BGRA, kW, kH);
    fillSolidRgb(bgra.mutableView(), 30, 210, 50, 255);

    RawVideoFrame nv12FromBgra = RawVideoFrame::create(PixelFormat::NV12, kW, kH);
    RawVideoFrame nv21FromBgra = RawVideoFrame::create(PixelFormat::NV21, kW, kH);
    RawVideoFrame rgb24FromNv12 = RawVideoFrame::create(PixelFormat::RGB24, kW, kH);
    RawVideoFrame bgr24FromNv21 = RawVideoFrame::create(PixelFormat::BGR24, kW, kH);

    FLUX_CHECK(VideoConverter::convert(bgra.view(), nv12FromBgra.mutableView()).ok());
    FLUX_CHECK(VideoConverter::convert(bgra.view(), nv21FromBgra.mutableView()).ok());
    FLUX_CHECK(VideoConverter::convert(nv12FromBgra.view(), rgb24FromNv12.mutableView()).ok());
    FLUX_CHECK(VideoConverter::convert(nv21FromBgra.view(), bgr24FromNv21.mutableView()).ok());

    uint8_t r = 0, g = 0, b = 0, a = 0;
    readRgbPixel(rgb24FromNv12.view(), 8, 8, r, g, b, a);
    FLUX_CHECK(absDiff(r, 30) <= 10 && absDiff(g, 210) <= 10 && absDiff(b, 50) <= 10);

    readRgbPixel(bgr24FromNv21.view(), 8, 8, r, g, b, a);
    FLUX_CHECK(absDiff(r, 30) <= 10 && absDiff(g, 210) <= 10 && absDiff(b, 50) <= 10);
}

// ---------------------------------------------------------------------------
// 4. Custom padded stride support (sentinel bytes untouched after conversion)
// ---------------------------------------------------------------------------
void testCustomPaddedStrideSupport() {
    constexpr int32_t kW = 24;
    constexpr int32_t kH = 16;
    constexpr int32_t kPad = 16;
    constexpr uint8_t kSentinel = 0xCD;

    // Allocate padded BGRA source (stride = kW * 4 + kPad)
    const int32_t bgraStride = kW * 4 + kPad;
    std::vector<uint8_t> bgraBuf(static_cast<size_t>(bgraStride) * kH, kSentinel);
    auto bgraView = MutableRawVideoFrameView::fromPacked(
        PixelFormat::BGRA, bgraBuf.data(), bgraStride, kW, kH);
    fillSolidRgb(bgraView, 220, 40, 30, 255);

    // Allocate padded I420 destination (strideY = kW + kPad, strideUV = kW/2 + kPad)
    const int32_t yStride = kW + kPad;
    const int32_t uvStride = kW / 2 + kPad;
    std::vector<uint8_t> yPlane(static_cast<size_t>(yStride) * kH, kSentinel);
    std::vector<uint8_t> uPlane(static_cast<size_t>(uvStride) * (kH / 2), kSentinel);
    std::vector<uint8_t> vPlane(static_cast<size_t>(uvStride) * (kH / 2), kSentinel);

    auto i420View = MutableRawVideoFrameView::fromI420(
        yPlane.data(), yStride,
        uPlane.data(), uvStride,
        vPlane.data(), uvStride,
        kW, kH);

    FLUX_CHECK(VideoConverter::convert(bgraView.asConstView(), i420View).ok());

    // Verify padding sentinel bytes at the tail of every row were NEVER overwritten
    for (int32_t y = 0; y < kH; ++y) {
        for (int32_t x = kW; x < yStride; ++x) {
            FLUX_CHECK(yPlane[static_cast<size_t>(y) * yStride + x] == kSentinel);
        }
    }
    for (int32_t y = 0; y < kH / 2; ++y) {
        for (int32_t x = kW / 2; x < uvStride; ++x) {
            FLUX_CHECK(uPlane[static_cast<size_t>(y) * uvStride + x] == kSentinel);
            FLUX_CHECK(vPlane[static_cast<size_t>(y) * uvStride + x] == kSentinel);
        }
    }

    // Convert padded I420 back to contiguous RGB24 and verify color accuracy
    RawVideoFrame rgb24 = RawVideoFrame::create(PixelFormat::RGB24, kW, kH);
    FLUX_CHECK(VideoConverter::convert(i420View.asConstView(), rgb24.mutableView()).ok());
    uint8_t r = 0, g = 0, b = 0, a = 0;
    readRgbPixel(rgb24.view(), kW / 2, kH / 2, r, g, b, a);
    FLUX_CHECK(absDiff(r, 220) <= 10 && absDiff(g, 40) <= 10 && absDiff(b, 30) <= 10);
}

// ---------------------------------------------------------------------------
// 5. Scaling across all 10 pixel formats (including YUY2 & RGB24/BGR24)
// ---------------------------------------------------------------------------
void testScalingAllFormats() {
    const PixelFormat allFormats[] = {
        PixelFormat::I420,
        PixelFormat::YV12,
        PixelFormat::NV12,
        PixelFormat::NV21,
        PixelFormat::YUY2,
        PixelFormat::RGB24,
        PixelFormat::BGR24,
        PixelFormat::RGBA,
        PixelFormat::BGRA,
        PixelFormat::ARGB,
    };

    // Start from a solid blue RGB24 reference (64x48)
    RawVideoFrame refRgb = RawVideoFrame::create(PixelFormat::RGB24, 64, 48);
    fillSolidRgb(refRgb.mutableView(), 30, 50, 230, 255);

    for (PixelFormat fmt : allFormats) {
        RawVideoFrame src = RawVideoFrame::create(fmt, 64, 48);
        FLUX_CHECK(VideoConverter::convert(refRgb.view(), src.mutableView()).ok());

        // Downscale 64x48 -> 32x24
        RawVideoFrame small = RawVideoFrame::create(fmt, 32, 24);
        FLUX_CHECK(VideoConverter::scale(src.view(), small.mutableView(), ScaleFilter::Box).ok());

        // Verify color integrity (especially critical for YUY2 chroma interleaving)
        RawVideoFrame checkRgb = RawVideoFrame::create(PixelFormat::RGB24, 32, 24);
        FLUX_CHECK(VideoConverter::convert(small.view(), checkRgb.mutableView()).ok());
        uint8_t r = 0, g = 0, b = 0, a = 0;
        readRgbPixel(checkRgb.view(), 16, 12, r, g, b, a);
        FLUX_CHECK(absDiff(r, 30) <= 12 && absDiff(g, 50) <= 12 && absDiff(b, 230) <= 12);

        // Upscale 32x24 -> 64x48
        RawVideoFrame large = RawVideoFrame::create(fmt, 64, 48);
        FLUX_CHECK(VideoConverter::scale(small.view(), large.mutableView(), ScaleFilter::Bilinear).ok());
    }
}

// ---------------------------------------------------------------------------
// 6. Non-square rotation (64x32 -> 32x64 for 90/270 deg) & 4x90 identity check
// ---------------------------------------------------------------------------
void testRotationNonSquare() {
    constexpr int32_t kW = 64;
    constexpr int32_t kH = 32;

    // Build a 64x32 I420 frame with a bright marker in the TOP-LEFT quadrant (Y=220)
    // and dark background everywhere else (Y=20).
    RawVideoFrame srcI420 = RawVideoFrame::create(PixelFormat::I420, kW, kH);
    auto v = srcI420.mutableView();
    std::memset(v.data[0], 20, static_cast<size_t>(v.stride[0]) * kH);
    std::memset(v.data[1], 128, static_cast<size_t>(v.stride[1]) * (kH / 2));
    std::memset(v.data[2], 128, static_cast<size_t>(v.stride[2]) * (kH / 2));
    for (int32_t y = 0; y < kH / 2; ++y) {
        for (int32_t x = 0; x < kW / 2; ++x) {
            v.data[0][y * v.stride[0] + x] = 220;
        }
    }

    // 90 deg clockwise: 64x32 -> 32x64; top-left moves to TOP-RIGHT (x >= 16, y < 32)
    RawVideoFrame rot90 = RawVideoFrame::create(PixelFormat::I420, kH, kW);
    FLUX_CHECK(VideoConverter::rotate(srcI420.view(), rot90.mutableView(), Rotation::Rotate90).ok());
    auto r90v = rot90.view();
    FLUX_CHECK(r90v.data[0][8 * r90v.stride[0] + 24] == 220);  // top-right bright
    FLUX_CHECK(r90v.data[0][8 * r90v.stride[0] + 8] == 20);    // top-left dark
    FLUX_CHECK(r90v.data[0][48 * r90v.stride[0] + 24] == 20);  // bottom-right dark

    // 180 deg: 64x32 -> 64x32; top-left moves to BOTTOM-RIGHT (x >= 32, y >= 16)
    RawVideoFrame rot180 = RawVideoFrame::create(PixelFormat::I420, kW, kH);
    FLUX_CHECK(VideoConverter::rotate(srcI420.view(), rot180.mutableView(), Rotation::Rotate180).ok());
    auto r180v = rot180.view();
    FLUX_CHECK(r180v.data[0][24 * r180v.stride[0] + 48] == 220);
    FLUX_CHECK(r180v.data[0][8 * r180v.stride[0] + 8] == 20);

    // 270 deg clockwise: 64x32 -> 32x64; top-left moves to BOTTOM-LEFT (x < 16, y >= 32)
    RawVideoFrame rot270 = RawVideoFrame::create(PixelFormat::I420, kH, kW);
    FLUX_CHECK(VideoConverter::rotate(srcI420.view(), rot270.mutableView(), Rotation::Rotate270).ok());
    auto r270v = rot270.view();
    FLUX_CHECK(r270v.data[0][48 * r270v.stride[0] + 8] == 220);
    FLUX_CHECK(r270v.data[0][8 * r270v.stride[0] + 24] == 20);

    // Rotating 90 degrees four times restores the original I420 frame bit-for-bit
    RawVideoFrame r2 = RawVideoFrame::create(PixelFormat::I420, kW, kH);
    RawVideoFrame r3 = RawVideoFrame::create(PixelFormat::I420, kH, kW);
    RawVideoFrame r4 = RawVideoFrame::create(PixelFormat::I420, kW, kH);
    FLUX_CHECK(VideoConverter::rotate(rot90.view(), r2.mutableView(), Rotation::Rotate90).ok());
    FLUX_CHECK(VideoConverter::rotate(r2.view(), r3.mutableView(), Rotation::Rotate90).ok());
    FLUX_CHECK(VideoConverter::rotate(r3.view(), r4.mutableView(), Rotation::Rotate90).ok());
    FLUX_CHECK(std::memcmp(srcI420.bytes().data(), r4.bytes().data(), srcI420.bytes().size()) == 0);

    // Non-square 90-degree rotation across NV12, NV21, BGRA, RGB24, YUY2
    const PixelFormat rotFormats[] = {
        PixelFormat::YV12, PixelFormat::NV12, PixelFormat::NV21,
        PixelFormat::BGRA, PixelFormat::RGB24, PixelFormat::YUY2,
    };
    for (PixelFormat fmt : rotFormats) {
        RawVideoFrame src = RawVideoFrame::create(fmt, kW, kH);
        RawVideoFrame dst = RawVideoFrame::create(fmt, kH, kW);
        FLUX_CHECK(VideoConverter::convert(srcI420.view(), src.mutableView()).ok());
        FLUX_CHECK(VideoConverter::rotate(src.view(), dst.mutableView(), Rotation::Rotate90).ok());

        RawVideoFrame backI420 = RawVideoFrame::create(PixelFormat::I420, kH, kW);
        FLUX_CHECK(VideoConverter::convert(dst.view(), backI420.mutableView()).ok());
        auto bv = backI420.view();
        FLUX_CHECK(bv.data[0][8 * bv.stride[0] + 24] > 180);  // top-right bright
        FLUX_CHECK(bv.data[0][8 * bv.stride[0] + 8] < 60);    // top-left dark
    }

    // Wrong destination dimensions for 90 deg rotation must fail cleanly
    RawVideoFrame badDst = RawVideoFrame::create(PixelFormat::I420, kW, kH);
    FLUX_CHECK(!VideoConverter::rotate(srcI420.view(), badDst.mutableView(), Rotation::Rotate90).ok());
}

// ---------------------------------------------------------------------------
// 7. convertAndScale combined helper & error guards
// ---------------------------------------------------------------------------
void testConvertAndScaleAndErrors() {
    // 64x48 BGRA -> 32x24 NV12
    RawVideoFrame bgra = RawVideoFrame::create(PixelFormat::BGRA, 64, 48);
    fillSolidRgb(bgra.mutableView(), 230, 180, 40, 255);

    RawVideoFrame nv12 = RawVideoFrame::create(PixelFormat::NV12, 32, 24);
    FLUX_CHECK(VideoConverter::convertAndScale(bgra.view(), nv12.mutableView(), ScaleFilter::Box).ok());

    RawVideoFrame rgbCheck = RawVideoFrame::create(PixelFormat::RGB24, 32, 24);
    FLUX_CHECK(VideoConverter::convert(nv12.view(), rgbCheck.mutableView()).ok());
    uint8_t r = 0, g = 0, b = 0, a = 0;
    readRgbPixel(rgbCheck.view(), 16, 12, r, g, b, a);
    FLUX_CHECK(absDiff(r, 230) <= 12 && absDiff(g, 180) <= 12 && absDiff(b, 40) <= 12);

    // 64x48 YUY2 -> 32x24 I420
    RawVideoFrame yuy2 = RawVideoFrame::create(PixelFormat::YUY2, 64, 48);
    FLUX_CHECK(VideoConverter::convert(bgra.view(), yuy2.mutableView()).ok());
    RawVideoFrame i420 = RawVideoFrame::create(PixelFormat::I420, 32, 24);
    FLUX_CHECK(VideoConverter::convertAndScale(yuy2.view(), i420.mutableView()).ok());

    // Error guards
    RawVideoFrameView emptyView{};
    MutableRawVideoFrameView emptyDst{};
    FLUX_CHECK(!VideoConverter::convert(emptyView, nv12.mutableView()).ok());
    FLUX_CHECK(!VideoConverter::convert(bgra.view(), emptyDst).ok());
    FLUX_CHECK(!VideoConverter::convert(bgra.view(), nv12.mutableView()).ok());  // size mismatch
    FLUX_CHECK(!VideoConverter::scale(bgra.view(), nv12.mutableView()).ok());    // format mismatch
    FLUX_CHECK(!VideoConverter::rotate(bgra.view(), nv12.mutableView(), Rotation::None).ok());
}

}  // namespace

int main() {
    testFrameViewAndBufferHelpers();
    testRgbChannelOrderAccuracy();
    testYuvFormatMatrixRoundtrip();
    testCustomPaddedStrideSupport();
    testScalingAllFormats();
    testRotationNonSquare();
    testConvertAndScaleAndErrors();

    std::cout << "[PASS] test_video_converter (all 7 test suites passed)\n";
    return 0;
}
