//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#include <fluxrtc/video_converter.hpp>

#if defined(_WIN32)
#include "WinD3D11Context.hpp"
#endif

#include <libyuv.h>

#include <string>

namespace fluxrtc {

namespace {

libyuv::FilterMode toLibyuvFilter(ScaleFilter filter) noexcept {
    switch (filter) {
        case ScaleFilter::None:     return libyuv::kFilterNone;
        case ScaleFilter::Linear:   return libyuv::kFilterLinear;
        case ScaleFilter::Bilinear: return libyuv::kFilterBilinear;
        case ScaleFilter::Box:      return libyuv::kFilterBox;
        default:                    return libyuv::kFilterBilinear;
    }
}

libyuv::RotationMode toLibyuvRotation(Rotation rotation) noexcept {
    switch (rotation) {
        case Rotation::None:      return libyuv::kRotate0;
        case Rotation::Rotate90:  return libyuv::kRotate90;
        case Rotation::Rotate180: return libyuv::kRotate180;
        case Rotation::Rotate270: return libyuv::kRotate270;
        default:                  return libyuv::kRotate0;
    }
}

Status copySameFormat(const RawVideoFrameView& src, const MutableRawVideoFrameView& dst) {
    const int32_t w = src.width;
    const int32_t h = src.height;
    int ret = 0;

    switch (src.format) {
        case PixelFormat::I420:
        case PixelFormat::YV12:
            ret = libyuv::I420Copy(src.data[0], src.stride[0],
                                   src.data[1], src.stride[1],
                                   src.data[2], src.stride[2],
                                   dst.data[0], dst.stride[0],
                                   dst.data[1], dst.stride[1],
                                   dst.data[2], dst.stride[2],
                                   w, h);
            break;
        case PixelFormat::NV12:
        case PixelFormat::NV21:
            ret = libyuv::NV12Copy(src.data[0], src.stride[0],
                                   src.data[1], src.stride[1],
                                   dst.data[0], dst.stride[0],
                                   dst.data[1], dst.stride[1],
                                   w, h);
            break;
        case PixelFormat::YUY2:
            libyuv::CopyPlane(src.data[0], src.stride[0],
                              dst.data[0], dst.stride[0],
                              ((w + 1) & ~1) * 2, h);
            break;
        case PixelFormat::RGB24:
        case PixelFormat::BGR24:
            libyuv::CopyPlane(src.data[0], src.stride[0],
                              dst.data[0], dst.stride[0],
                              w * 3, h);
            break;
        case PixelFormat::RGBA:
        case PixelFormat::BGRA:
        case PixelFormat::ARGB:
            libyuv::CopyPlane(src.data[0], src.stride[0],
                              dst.data[0], dst.stride[0],
                              w * 4, h);
            break;
        case PixelFormat::Unknown:
        default:
            return Status::Error(-1, "Unsupported pixel format for copy");
    }

    return ret == 0 ? Status::Ok() : Status::Error(ret, "libyuv copy failed");
}

// Note on libyuv byte-order naming on little-endian CPUs:
//   libyuv::RAW   == memory [R, G, B]    == PixelFormat::RGB24
//   libyuv::RGB24 == memory [B, G, R]    == PixelFormat::BGR24
//   libyuv::ABGR  == memory [R, G, B, A] == PixelFormat::RGBA
//   libyuv::ARGB  == memory [B, G, R, A] == PixelFormat::BGRA
//   libyuv::BGRA  == memory [A, R, G, B] == PixelFormat::ARGB
Status convertToI420(const RawVideoFrameView& src, const MutableRawVideoFrameView& dst) {
    const int32_t w = src.width;
    const int32_t h = src.height;
    int ret = -1;

    switch (src.format) {
        case PixelFormat::I420:
            ret = libyuv::I420Copy(src.data[0], src.stride[0],
                                   src.data[1], src.stride[1],
                                   src.data[2], src.stride[2],
                                   dst.data[0], dst.stride[0],
                                   dst.data[1], dst.stride[1],
                                   dst.data[2], dst.stride[2],
                                   w, h);
            break;
        case PixelFormat::YV12:
            ret = libyuv::I420Copy(src.data[0], src.stride[0],
                                   src.data[2], src.stride[2], // U
                                   src.data[1], src.stride[1], // V
                                   dst.data[0], dst.stride[0],
                                   dst.data[1], dst.stride[1],
                                   dst.data[2], dst.stride[2],
                                   w, h);
            break;
        case PixelFormat::NV12:
            ret = libyuv::NV12ToI420(src.data[0], src.stride[0],
                                     src.data[1], src.stride[1],
                                     dst.data[0], dst.stride[0],
                                     dst.data[1], dst.stride[1],
                                     dst.data[2], dst.stride[2],
                                     w, h);
            break;
        case PixelFormat::NV21:
            ret = libyuv::NV21ToI420(src.data[0], src.stride[0],
                                     src.data[1], src.stride[1],
                                     dst.data[0], dst.stride[0],
                                     dst.data[1], dst.stride[1],
                                     dst.data[2], dst.stride[2],
                                     w, h);
            break;
        case PixelFormat::YUY2:
            ret = libyuv::YUY2ToI420(src.data[0], src.stride[0],
                                     dst.data[0], dst.stride[0],
                                     dst.data[1], dst.stride[1],
                                     dst.data[2], dst.stride[2],
                                     w, h);
            break;
        case PixelFormat::RGB24:
            ret = libyuv::RAWToI420(src.data[0], src.stride[0],
                                    dst.data[0], dst.stride[0],
                                    dst.data[1], dst.stride[1],
                                    dst.data[2], dst.stride[2],
                                    w, h);
            break;
        case PixelFormat::BGR24:
            ret = libyuv::RGB24ToI420(src.data[0], src.stride[0],
                                      dst.data[0], dst.stride[0],
                                      dst.data[1], dst.stride[1],
                                      dst.data[2], dst.stride[2],
                                      w, h);
            break;
        case PixelFormat::RGBA:
            ret = libyuv::ABGRToI420(src.data[0], src.stride[0],
                                     dst.data[0], dst.stride[0],
                                     dst.data[1], dst.stride[1],
                                     dst.data[2], dst.stride[2],
                                     w, h);
            break;
        case PixelFormat::BGRA:
            ret = libyuv::ARGBToI420(src.data[0], src.stride[0],
                                     dst.data[0], dst.stride[0],
                                     dst.data[1], dst.stride[1],
                                     dst.data[2], dst.stride[2],
                                     w, h);
            break;
        case PixelFormat::ARGB:
            ret = libyuv::BGRAToI420(src.data[0], src.stride[0],
                                     dst.data[0], dst.stride[0],
                                     dst.data[1], dst.stride[1],
                                     dst.data[2], dst.stride[2],
                                     w, h);
            break;
        case PixelFormat::Unknown:
        default:
            return Status::Error(-1, "Unsupported source pixel format");
    }

    return ret == 0 ? Status::Ok() : Status::Error(ret, "convertToI420 failed");
}

Status convertFromI420(const RawVideoFrameView& src, const MutableRawVideoFrameView& dst) {
    const int32_t w = src.width;
    const int32_t h = src.height;
    int ret = -1;

    switch (dst.format) {
        case PixelFormat::I420:
            ret = libyuv::I420Copy(src.data[0], src.stride[0],
                                   src.data[1], src.stride[1],
                                   src.data[2], src.stride[2],
                                   dst.data[0], dst.stride[0],
                                   dst.data[1], dst.stride[1],
                                   dst.data[2], dst.stride[2],
                                   w, h);
            break;
        case PixelFormat::YV12:
            ret = libyuv::I420Copy(src.data[0], src.stride[0],
                                   src.data[1], src.stride[1],
                                   src.data[2], src.stride[2],
                                   dst.data[0], dst.stride[0],
                                   dst.data[2], dst.stride[2], // U
                                   dst.data[1], dst.stride[1], // V
                                   w, h);
            break;
        case PixelFormat::NV12:
            ret = libyuv::I420ToNV12(src.data[0], src.stride[0],
                                     src.data[1], src.stride[1],
                                     src.data[2], src.stride[2],
                                     dst.data[0], dst.stride[0],
                                     dst.data[1], dst.stride[1],
                                     w, h);
            break;
        case PixelFormat::NV21:
            ret = libyuv::I420ToNV21(src.data[0], src.stride[0],
                                     src.data[1], src.stride[1],
                                     src.data[2], src.stride[2],
                                     dst.data[0], dst.stride[0],
                                     dst.data[1], dst.stride[1],
                                     w, h);
            break;
        case PixelFormat::YUY2:
            ret = libyuv::I420ToYUY2(src.data[0], src.stride[0],
                                     src.data[1], src.stride[1],
                                     src.data[2], src.stride[2],
                                     dst.data[0], dst.stride[0],
                                     w, h);
            break;
        case PixelFormat::RGB24:
            ret = libyuv::I420ToRAW(src.data[0], src.stride[0],
                                    src.data[1], src.stride[1],
                                    src.data[2], src.stride[2],
                                    dst.data[0], dst.stride[0],
                                    w, h);
            break;
        case PixelFormat::BGR24:
            ret = libyuv::I420ToRGB24(src.data[0], src.stride[0],
                                      src.data[1], src.stride[1],
                                      src.data[2], src.stride[2],
                                      dst.data[0], dst.stride[0],
                                      w, h);
            break;
        case PixelFormat::RGBA:
            ret = libyuv::I420ToABGR(src.data[0], src.stride[0],
                                     src.data[1], src.stride[1],
                                     src.data[2], src.stride[2],
                                     dst.data[0], dst.stride[0],
                                     w, h);
            break;
        case PixelFormat::BGRA:
            ret = libyuv::I420ToARGB(src.data[0], src.stride[0],
                                     src.data[1], src.stride[1],
                                     src.data[2], src.stride[2],
                                     dst.data[0], dst.stride[0],
                                     w, h);
            break;
        case PixelFormat::ARGB:
            ret = libyuv::I420ToBGRA(src.data[0], src.stride[0],
                                     src.data[1], src.stride[1],
                                     src.data[2], src.stride[2],
                                     dst.data[0], dst.stride[0],
                                     w, h);
            break;
        case PixelFormat::Unknown:
        default:
            return Status::Error(-1, "Unsupported destination pixel format");
    }

    return ret == 0 ? Status::Ok() : Status::Error(ret, "convertFromI420 failed");
}

// Fast direct conversion paths avoiding intermediate staging buffers.
// Returns true if handled directly, false to fall back to I420 staging.
bool tryDirectConvert(const RawVideoFrameView& src, const MutableRawVideoFrameView& dst, Status& outStatus) {
    const int32_t w = src.width;
    const int32_t h = src.height;
    int ret = -1;

    if (src.format == PixelFormat::YUY2 && dst.format == PixelFormat::NV12) {
        ret = libyuv::YUY2ToNV12(src.data[0], src.stride[0],
                                 dst.data[0], dst.stride[0],
                                 dst.data[1], dst.stride[1], w, h);
    } else if (src.format == PixelFormat::YUY2 && dst.format == PixelFormat::BGRA) {
        ret = libyuv::YUY2ToARGB(src.data[0], src.stride[0], dst.data[0], dst.stride[0], w, h);
    } else if (src.format == PixelFormat::NV12 && dst.format == PixelFormat::BGRA) {
        ret = libyuv::NV12ToARGB(src.data[0], src.stride[0], src.data[1], src.stride[1],
                                 dst.data[0], dst.stride[0], w, h);
    } else if (src.format == PixelFormat::NV12 && dst.format == PixelFormat::RGBA) {
        ret = libyuv::NV12ToABGR(src.data[0], src.stride[0], src.data[1], src.stride[1],
                                 dst.data[0], dst.stride[0], w, h);
    } else if (src.format == PixelFormat::NV12 && dst.format == PixelFormat::RGB24) {
        ret = libyuv::NV12ToRAW(src.data[0], src.stride[0], src.data[1], src.stride[1],
                                dst.data[0], dst.stride[0], w, h);
    } else if (src.format == PixelFormat::NV12 && dst.format == PixelFormat::BGR24) {
        ret = libyuv::NV12ToRGB24(src.data[0], src.stride[0], src.data[1], src.stride[1],
                                  dst.data[0], dst.stride[0], w, h);
    } else if (src.format == PixelFormat::NV21 && dst.format == PixelFormat::BGRA) {
        ret = libyuv::NV21ToARGB(src.data[0], src.stride[0], src.data[1], src.stride[1],
                                 dst.data[0], dst.stride[0], w, h);
    } else if (src.format == PixelFormat::NV21 && dst.format == PixelFormat::RGBA) {
        ret = libyuv::NV21ToABGR(src.data[0], src.stride[0], src.data[1], src.stride[1],
                                 dst.data[0], dst.stride[0], w, h);
    } else if (src.format == PixelFormat::NV21 && dst.format == PixelFormat::RGB24) {
        ret = libyuv::NV21ToRAW(src.data[0], src.stride[0], src.data[1], src.stride[1],
                                dst.data[0], dst.stride[0], w, h);
    } else if (src.format == PixelFormat::NV21 && dst.format == PixelFormat::BGR24) {
        ret = libyuv::NV21ToRGB24(src.data[0], src.stride[0], src.data[1], src.stride[1],
                                  dst.data[0], dst.stride[0], w, h);
    } else if (src.format == PixelFormat::BGRA && dst.format == PixelFormat::NV12) {
        ret = libyuv::ARGBToNV12(src.data[0], src.stride[0],
                                 dst.data[0], dst.stride[0], dst.data[1], dst.stride[1], w, h);
    } else if (src.format == PixelFormat::BGRA && dst.format == PixelFormat::NV21) {
        ret = libyuv::ARGBToNV21(src.data[0], src.stride[0],
                                 dst.data[0], dst.stride[0], dst.data[1], dst.stride[1], w, h);
    } else if (src.format == PixelFormat::RGBA && dst.format == PixelFormat::NV12) {
        ret = libyuv::ABGRToNV12(src.data[0], src.stride[0],
                                 dst.data[0], dst.stride[0], dst.data[1], dst.stride[1], w, h);
    } else if (src.format == PixelFormat::RGBA && dst.format == PixelFormat::NV21) {
        ret = libyuv::ABGRToNV21(src.data[0], src.stride[0],
                                 dst.data[0], dst.stride[0], dst.data[1], dst.stride[1], w, h);
    } else if (src.format == PixelFormat::BGRA && dst.format == PixelFormat::RGB24) {
        ret = libyuv::ARGBToRAW(src.data[0], src.stride[0], dst.data[0], dst.stride[0], w, h);
    } else if (src.format == PixelFormat::BGRA && dst.format == PixelFormat::BGR24) {
        ret = libyuv::ARGBToRGB24(src.data[0], src.stride[0], dst.data[0], dst.stride[0], w, h);
    } else if (src.format == PixelFormat::BGRA && dst.format == PixelFormat::RGBA) {
        ret = libyuv::ARGBToABGR(src.data[0], src.stride[0], dst.data[0], dst.stride[0], w, h);
    } else if (src.format == PixelFormat::BGRA && dst.format == PixelFormat::ARGB) {
        ret = libyuv::ARGBToBGRA(src.data[0], src.stride[0], dst.data[0], dst.stride[0], w, h);
    } else if (src.format == PixelFormat::RGBA && dst.format == PixelFormat::BGRA) {
        ret = libyuv::ABGRToARGB(src.data[0], src.stride[0], dst.data[0], dst.stride[0], w, h);
    } else if (src.format == PixelFormat::ARGB && dst.format == PixelFormat::BGRA) {
        ret = libyuv::BGRAToARGB(src.data[0], src.stride[0], dst.data[0], dst.stride[0], w, h);
    } else if (src.format == PixelFormat::RGB24 && dst.format == PixelFormat::BGRA) {
        ret = libyuv::RAWToARGB(src.data[0], src.stride[0], dst.data[0], dst.stride[0], w, h);
    } else if (src.format == PixelFormat::BGR24 && dst.format == PixelFormat::BGRA) {
        ret = libyuv::RGB24ToARGB(src.data[0], src.stride[0], dst.data[0], dst.stride[0], w, h);
    } else if (src.format == PixelFormat::RGB24 && dst.format == PixelFormat::BGR24) {
        ret = libyuv::RAWToRGB24(src.data[0], src.stride[0], dst.data[0], dst.stride[0], w, h);
    } else if (src.format == PixelFormat::BGR24 && dst.format == PixelFormat::RGB24) {
        ret = libyuv::RAWToRGB24(src.data[0], src.stride[0], dst.data[0], dst.stride[0], w, h);
    } else {
        return false;
    }

    outStatus = (ret == 0) ? Status::Ok() : Status::Error(ret, "libyuv direct conversion failed");
    return true;
}

bool isRgbFormat(PixelFormat fmt) noexcept {
    switch (fmt) {
        case PixelFormat::RGB24:
        case PixelFormat::BGR24:
        case PixelFormat::RGBA:
        case PixelFormat::BGRA:
        case PixelFormat::ARGB:
            return true;
        default:
            return false;
    }
}

} // namespace

Status VideoConverter::convert(const RawVideoFrameView& src, const MutableRawVideoFrameView& dst) {
    if (!src.isValid() || !dst.isValid()) {
        return Status::Error(-1, "Invalid source or destination video frame view");
    }
    if (src.width != dst.width || src.height != dst.height) {
        return Status::Error(-1, "Source and destination dimensions must match for convert()");
    }
#if defined(_WIN32)
    if (src.isGpu() && src.gpu.type == FrameMemoryType::D3D11Texture) {
        RawVideoFrame cpuFrame;
        if (auto st = detail::downloadD3D11TextureToCpu(src.gpu, src.width, src.height, dst.format, cpuFrame); !st) {
            return st;
        }
        return copySameFormat(cpuFrame.view(), dst);
    }
#endif
    if (src.format == dst.format) {
        return copySameFormat(src, dst);
    }
    if (dst.format == PixelFormat::I420) {
        return convertToI420(src, dst);
    }
    if (src.format == PixelFormat::I420) {
        return convertFromI420(src, dst);
    }

    Status directStatus;
    if (tryDirectConvert(src, dst, directStatus)) {
        return directStatus;
    }

    // Lossless RGB <-> RGB fallback via BGRA (libyuv::ARGB) to avoid 4:2:0 chroma subsampling
    if (isRgbFormat(src.format) && isRgbFormat(dst.format)) {
        RawVideoFrame tmpBgra = RawVideoFrame::create(PixelFormat::BGRA, src.width, src.height, src.pts);
        if (tmpBgra.empty()) {
            return Status::Error(-1, "Failed to allocate intermediate BGRA frame");
        }
        Status st = convert(src, tmpBgra.mutableView());
        if (!st.ok()) {
            return st;
        }
        return convert(tmpBgra.view(), dst);
    }

    // General YUV/RGB cross-format fallback via I420 staging
    RawVideoFrame tmpI420 = RawVideoFrame::create(PixelFormat::I420, src.width, src.height, src.pts);
    if (tmpI420.empty()) {
        return Status::Error(-1, "Failed to allocate intermediate I420 frame");
    }
    Status st = convertToI420(src, tmpI420.mutableView());
    if (!st.ok()) {
        return st;
    }
    return convertFromI420(tmpI420.view(), dst);
}

Status VideoConverter::scale(const RawVideoFrameView& src,
                             const MutableRawVideoFrameView& dst,
                             ScaleFilter filter) {
    if (!src.isValid() || !dst.isValid()) {
        return Status::Error(-1, "Invalid source or destination video frame view");
    }
    if (src.format != dst.format) {
        return Status::Error(-1, "Source and destination formats must match for scale()");
    }
    if (src.width == dst.width && src.height == dst.height) {
        return copySameFormat(src, dst);
    }

    const libyuv::FilterMode mode = toLibyuvFilter(filter);
    int ret = -1;

    switch (src.format) {
        case PixelFormat::I420:
        case PixelFormat::YV12:
            ret = libyuv::I420Scale(src.data[0], src.stride[0],
                                    src.data[1], src.stride[1],
                                    src.data[2], src.stride[2],
                                    src.width, src.height,
                                    dst.data[0], dst.stride[0],
                                    dst.data[1], dst.stride[1],
                                    dst.data[2], dst.stride[2],
                                    dst.width, dst.height,
                                    mode);
            break;
        case PixelFormat::NV12:
        case PixelFormat::NV21:
            ret = libyuv::NV12Scale(src.data[0], src.stride[0],
                                    src.data[1], src.stride[1],
                                    src.width, src.height,
                                    dst.data[0], dst.stride[0],
                                    dst.data[1], dst.stride[1],
                                    dst.width, dst.height,
                                    mode);
            break;
        case PixelFormat::RGBA:
        case PixelFormat::BGRA:
        case PixelFormat::ARGB:
            // 4-byte per-channel interpolation is independent of channel order
            ret = libyuv::ARGBScale(src.data[0], src.stride[0], src.width, src.height,
                                    dst.data[0], dst.stride[0], dst.width, dst.height,
                                    mode);
            break;
        case PixelFormat::RGB24:
        case PixelFormat::BGR24: {
            RawVideoFrame srcBgra = RawVideoFrame::create(PixelFormat::BGRA, src.width, src.height, src.pts);
            RawVideoFrame dstBgra = RawVideoFrame::create(PixelFormat::BGRA, dst.width, dst.height, dst.pts);
            if (srcBgra.empty() || dstBgra.empty()) {
                return Status::Error(-1, "Failed to allocate intermediate BGRA frames for RGB24 scaling");
            }
            Status st = convert(src, srcBgra.mutableView());
            if (!st.ok()) return st;
            st = scale(srcBgra.view(), dstBgra.mutableView(), filter);
            if (!st.ok()) return st;
            return convert(dstBgra.view(), dst);
        }
        case PixelFormat::YUY2: {
            // Convert YUY2 -> I420 -> scale -> YUY2 to preserve 4:2:2 chroma interleaving
            RawVideoFrame srcI420 = RawVideoFrame::create(PixelFormat::I420, src.width, src.height, src.pts);
            RawVideoFrame dstI420 = RawVideoFrame::create(PixelFormat::I420, dst.width, dst.height, dst.pts);
            if (srcI420.empty() || dstI420.empty()) {
                return Status::Error(-1, "Failed to allocate intermediate I420 frames for YUY2 scaling");
            }
            Status st = convertToI420(src, srcI420.mutableView());
            if (!st.ok()) return st;
            st = scale(srcI420.view(), dstI420.mutableView(), filter);
            if (!st.ok()) return st;
            return convertFromI420(dstI420.view(), dst);
        }
        case PixelFormat::Unknown:
        default:
            return Status::Error(-1, "Unsupported pixel format for scaling");
    }

    return ret == 0 ? Status::Ok() : Status::Error(ret, "libyuv scale failed");
}

Status VideoConverter::rotate(const RawVideoFrameView& src,
                              const MutableRawVideoFrameView& dst,
                              Rotation rotation) {
    if (!src.isValid() || !dst.isValid()) {
        return Status::Error(-1, "Invalid source or destination video frame view");
    }
    if (src.format != dst.format) {
        return Status::Error(-1, "Source and destination formats must match for rotate()");
    }

    const bool swapsDims = (rotation == Rotation::Rotate90 || rotation == Rotation::Rotate270);
    const int32_t expectedW = swapsDims ? src.height : src.width;
    const int32_t expectedH = swapsDims ? src.width : src.height;
    if (dst.width != expectedW || dst.height != expectedH) {
        return Status::Error(-1, "Destination dimensions do not match rotated source dimensions");
    }

    if (rotation == Rotation::None) {
        return copySameFormat(src, dst);
    }

    const libyuv::RotationMode mode = toLibyuvRotation(rotation);
    int ret = -1;

    switch (src.format) {
        case PixelFormat::I420:
        case PixelFormat::YV12:
            ret = libyuv::I420Rotate(src.data[0], src.stride[0],
                                     src.data[1], src.stride[1],
                                     src.data[2], src.stride[2],
                                     dst.data[0], dst.stride[0],
                                     dst.data[1], dst.stride[1],
                                     dst.data[2], dst.stride[2],
                                     src.width, src.height,
                                     mode);
            break;
        case PixelFormat::NV12:
        case PixelFormat::NV21: {
            RawVideoFrame rotI420 = RawVideoFrame::create(PixelFormat::I420, expectedW, expectedH, src.pts);
            if (rotI420.empty()) {
                return Status::Error(-1, "Failed to allocate intermediate I420 frame for NV12/NV21 rotation");
            }
            const auto i420View = rotI420.mutableView();
            if (src.format == PixelFormat::NV12) {
                ret = libyuv::NV12ToI420Rotate(src.data[0], src.stride[0],
                                               src.data[1], src.stride[1],
                                               i420View.data[0], i420View.stride[0],
                                               i420View.data[1], i420View.stride[1],
                                               i420View.data[2], i420View.stride[2],
                                               src.width, src.height,
                                               mode);
            } else {
                // NV21 has V,U interleaved; rotating into swapped U/V planes produces valid I420
                ret = libyuv::NV12ToI420Rotate(src.data[0], src.stride[0],
                                               src.data[1], src.stride[1],
                                               i420View.data[0], i420View.stride[0],
                                               i420View.data[2], i420View.stride[2],
                                               i420View.data[1], i420View.stride[1],
                                               src.width, src.height,
                                               mode);
            }
            if (ret != 0) {
                return Status::Error(ret, "libyuv NV12/NV21 rotate failed");
            }
            return convertFromI420(rotI420.view(), dst);
        }
        case PixelFormat::RGBA:
        case PixelFormat::BGRA:
        case PixelFormat::ARGB:
            ret = libyuv::ARGBRotate(src.data[0], src.stride[0],
                                     dst.data[0], dst.stride[0],
                                     src.width, src.height,
                                     mode);
            break;
        case PixelFormat::RGB24:
        case PixelFormat::BGR24: {
            RawVideoFrame srcBgra = RawVideoFrame::create(PixelFormat::BGRA, src.width, src.height, src.pts);
            RawVideoFrame dstBgra = RawVideoFrame::create(PixelFormat::BGRA, expectedW, expectedH, src.pts);
            if (srcBgra.empty() || dstBgra.empty()) {
                return Status::Error(-1, "Failed to allocate intermediate BGRA frames for RGB24 rotation");
            }
            Status st = convert(src, srcBgra.mutableView());
            if (!st.ok()) return st;
            st = rotate(srcBgra.view(), dstBgra.mutableView(), rotation);
            if (!st.ok()) return st;
            return convert(dstBgra.view(), dst);
        }
        case PixelFormat::YUY2: {
            RawVideoFrame srcI420 = RawVideoFrame::create(PixelFormat::I420, src.width, src.height, src.pts);
            RawVideoFrame rotI420 = RawVideoFrame::create(PixelFormat::I420, expectedW, expectedH, src.pts);
            if (srcI420.empty() || rotI420.empty()) {
                return Status::Error(-1, "Failed to allocate intermediate I420 frames for YUY2 rotation");
            }
            Status st = convertToI420(src, srcI420.mutableView());
            if (!st.ok()) return st;
            st = rotate(srcI420.view(), rotI420.mutableView(), rotation);
            if (!st.ok()) return st;
            return convertFromI420(rotI420.view(), dst);
        }
        case PixelFormat::Unknown:
        default:
            return Status::Error(-1, "Unsupported pixel format for rotation");
    }

    return ret == 0 ? Status::Ok() : Status::Error(ret, "libyuv rotate failed");
}

Status VideoConverter::convertAndScale(const RawVideoFrameView& src,
                                       const MutableRawVideoFrameView& dst,
                                       ScaleFilter filter) {
    if (!src.isValid() || !dst.isValid()) {
        return Status::Error(-1, "Invalid source or destination video frame view");
    }
#if defined(_WIN32)
    if (src.isGpu() && src.gpu.type == FrameMemoryType::D3D11Texture) {
        RawVideoFrame cpuFrame;
        const PixelFormat readFmt = (src.gpu.nativeFormat != PixelFormat::Unknown)
                                        ? src.gpu.nativeFormat
                                        : PixelFormat::BGRA;
        if (auto st = detail::downloadD3D11TextureToCpu(src.gpu, src.width, src.height, readFmt, cpuFrame); !st) {
            return st;
        }
        return convertAndScale(cpuFrame.view(), dst, filter);
    }
#endif
    if (src.format == dst.format) {
        return scale(src, dst, filter);
    }
    if (src.width == dst.width && src.height == dst.height) {
        return convert(src, dst);
    }

    if (src.format == PixelFormat::I420) {
        RawVideoFrame scaledI420 = RawVideoFrame::create(PixelFormat::I420, dst.width, dst.height, src.pts);
        if (scaledI420.empty()) {
            return Status::Error(-1, "Failed to allocate intermediate I420 frame");
        }
        Status st = scale(src, scaledI420.mutableView(), filter);
        if (!st.ok()) return st;
        return convertFromI420(scaledI420.view(), dst);
    }

    if (dst.format == PixelFormat::I420) {
        // When downscaling from 32-bit packed RGB/BGR (e.g. 4K/5K desktop BGRA -> 720p I420),
        // scale first on the packed buffer so color conversion runs on the much smaller frame.
        const int64_t srcPixels = static_cast<int64_t>(src.width) * static_cast<int64_t>(src.height);
        const int64_t dstPixels = static_cast<int64_t>(dst.width) * static_cast<int64_t>(dst.height);
        if ((src.format == PixelFormat::BGRA || src.format == PixelFormat::RGBA || src.format == PixelFormat::ARGB) &&
            dstPixels < srcPixels) {
            RawVideoFrame scaledPacked = RawVideoFrame::create(src.format, dst.width, dst.height, src.pts);
            if (scaledPacked.empty()) {
                return Status::Error(-1, "Failed to allocate intermediate scaled packed frame");
            }
            Status st = scale(src, scaledPacked.mutableView(), filter);
            if (!st.ok()) return st;
            return convertToI420(scaledPacked.view(), dst);
        }

        RawVideoFrame srcI420 = RawVideoFrame::create(PixelFormat::I420, src.width, src.height, src.pts);
        if (srcI420.empty()) {
            return Status::Error(-1, "Failed to allocate intermediate I420 frame");
        }
        Status st = convertToI420(src, srcI420.mutableView());
        if (!st.ok()) return st;
        return scale(srcI420.view(), dst, filter);
    }

    if (isRgbFormat(src.format) && isRgbFormat(dst.format)) {
        // Scale on the smaller side after converting to BGRA (or scale BGRA directly)
        RawVideoFrame srcBgra = RawVideoFrame::create(PixelFormat::BGRA, src.width, src.height, src.pts);
        RawVideoFrame dstBgra = RawVideoFrame::create(PixelFormat::BGRA, dst.width, dst.height, src.pts);
        if (srcBgra.empty() || dstBgra.empty()) {
            return Status::Error(-1, "Failed to allocate intermediate BGRA frames");
        }
        Status st = convert(src, srcBgra.mutableView());
        if (!st.ok()) return st;
        st = scale(srcBgra.view(), dstBgra.mutableView(), filter);
        if (!st.ok()) return st;
        return convert(dstBgra.view(), dst);
    }

    // General cross-format + resize: convert to I420 -> scale -> convert to dst
    RawVideoFrame srcI420 = RawVideoFrame::create(PixelFormat::I420, src.width, src.height, src.pts);
    RawVideoFrame dstI420 = RawVideoFrame::create(PixelFormat::I420, dst.width, dst.height, src.pts);
    if (srcI420.empty() || dstI420.empty()) {
        return Status::Error(-1, "Failed to allocate intermediate I420 frames");
    }
    Status st = convertToI420(src, srcI420.mutableView());
    if (!st.ok()) return st;
    st = scale(srcI420.view(), dstI420.mutableView(), filter);
    if (!st.ok()) return st;
    return convertFromI420(dstI420.view(), dst);
}

} // namespace fluxrtc
