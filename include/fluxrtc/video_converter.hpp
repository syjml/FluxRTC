//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#pragma once

#include <fluxrtc/export.hpp>
#include <fluxrtc/types.hpp>
#include <fluxrtc/video_frame.hpp>

namespace fluxrtc {

/// Stateless C++20 pixel format conversion, scaling, and rotation utility.
/// Backed internally by libyuv without exposing any third-party headers or macros.
class FLUX_API VideoConverter {
public:
    VideoConverter() = delete;

    /// Converts pixel format from `src` to `dst`.
    /// Requires `src.width == dst.width` and `src.height == dst.height`.
    /// Supports direct fast paths for common YUV/RGB pairs and automatic I420 staging
    /// for arbitrary supported format combinations.
    [[nodiscard]] static Status convert(const RawVideoFrameView& src,
                                        const MutableRawVideoFrameView& dst);

    /// Scales a raw video frame while preserving its pixel format.
    /// Requires `src.format == dst.format`.
    [[nodiscard]] static Status scale(const RawVideoFrameView& src,
                                      const MutableRawVideoFrameView& dst,
                                      ScaleFilter filter = ScaleFilter::Bilinear);

    /// Rotates a raw video frame by 0/90/180/270 degrees clockwise while preserving its format.
    /// Requires `dst` dimensions to match `(src.width, src.height)` for 0/180 degrees, or
    /// `(src.height, src.width)` for 90/270 degrees.
    [[nodiscard]] static Status rotate(const RawVideoFrameView& src,
                                       const MutableRawVideoFrameView& dst,
                                       Rotation rotation);

    /// Combined format conversion and scaling in a single call (useful for capture -> encoder).
    [[nodiscard]] static Status convertAndScale(const RawVideoFrameView& src,
                                                const MutableRawVideoFrameView& dst,
                                                ScaleFilter filter = ScaleFilter::Bilinear);
};

} // namespace fluxrtc
