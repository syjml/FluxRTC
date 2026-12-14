//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#pragma once

#include <fluxrtc/types.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string_view>
#include <vector>

namespace fluxrtc {

// ---------------------------------------------------------------------------
// Uncompressed Raw Video Pixel Formats, Rotation, and Scaling Filters
// ---------------------------------------------------------------------------
enum class PixelFormat : int32_t {
    Unknown = 0,
    I420    = 1, // Planar YUV 4:2:0 (Y, U, V)
    YV12    = 2, // Planar YUV 4:2:0 (Y, V, U)
    NV12    = 3, // Semi-planar YUV 4:2:0 (Y, interleaved UV)
    NV21    = 4, // Semi-planar YUV 4:2:0 (Y, interleaved VU)
    YUY2    = 5, // Packed YUV 4:2:2 (Y0 U0 Y1 V0)
    RGB24   = 6, // Packed 24-bit RGB (R, G, B in memory)
    BGR24   = 7, // Packed 24-bit BGR (B, G, R in memory)
    RGBA    = 8, // Packed 32-bit RGBA (R, G, B, A in memory)
    BGRA    = 9, // Packed 32-bit BGRA (B, G, R, A in memory)
    ARGB    = 10 // Packed 32-bit ARGB (A, R, G, B in memory)
};

enum class Rotation : int32_t {
    None      = 0,
    Rotate90  = 90,  // 90 degrees clockwise
    Rotate180 = 180,
    Rotate270 = 270  // 270 degrees clockwise (90 degrees counter-clockwise)
};

enum class ScaleFilter : int32_t {
    None     = 0, // Nearest-neighbor / point sampling
    Linear   = 1, // Horizontal linear interpolation
    Bilinear = 2, // Bilinear interpolation (good quality/speed default)
    Box      = 3  // Box filter (best for downscaling)
};

// ---------------------------------------------------------------------------
// Zero-Copy GPU Frame Memory Descriptor (opaque platform handles, zero OS header leak)
// ---------------------------------------------------------------------------
enum class FrameMemoryType : int32_t {
    Cpu           = 0, // System RAM planes in RawVideoFrameView::data[0..3]
    D3D11Texture  = 1, // Windows ID3D11Texture2D* (+ subresourceIndex & shared ID3D11Device*)
    CVPixelBuffer = 2  // Apple CVPixelBufferRef (IOSurface-backed)
};

struct GpuFrameHandle {
    FrameMemoryType type{FrameMemoryType::Cpu};
    /// Platform GPU device handle (Windows: ID3D11Device*, Apple: nullptr).
    void* device{nullptr};
    /// Platform GPU texture/surface handle (Windows: ID3D11Texture2D*, Apple: CVPixelBufferRef).
    void* texture{nullptr};
    /// Texture array slice index (e.g. Windows D3D11VA decode texture array index).
    uint32_t subresourceIndex{0};
    /// Optional cross-device shared handle (Windows HANDLE) when created with shared flag.
    void* sharedHandle{nullptr};
    /// Native GPU pixel format (e.g. PixelFormat::BGRA from WGC/DXGI, PixelFormat::NV12 from D3D11VA).
    PixelFormat nativeFormat{PixelFormat::Unknown};
    /// Reference-counted owner keeping underlying GPU texture / AVFrame / CVPixelBuffer alive.
    std::shared_ptr<void> keepAlive{};

    [[nodiscard]] bool isValid() const noexcept {
        return type != FrameMemoryType::Cpu && texture != nullptr;
    }
};

[[nodiscard]] constexpr std::string_view pixelFormatName(PixelFormat fmt) noexcept {
    switch (fmt) {
        case PixelFormat::I420:  return "I420";
        case PixelFormat::YV12:  return "YV12";
        case PixelFormat::NV12:  return "NV12";
        case PixelFormat::NV21:  return "NV21";
        case PixelFormat::YUY2:  return "YUY2";
        case PixelFormat::RGB24: return "RGB24";
        case PixelFormat::BGR24: return "BGR24";
        case PixelFormat::RGBA:  return "RGBA";
        case PixelFormat::BGRA:  return "BGRA";
        case PixelFormat::ARGB:  return "ARGB";
        case PixelFormat::Unknown:
        default:                 return "Unknown";
    }
}

[[nodiscard]] constexpr int32_t pixelFormatPlaneCount(PixelFormat fmt) noexcept {
    switch (fmt) {
        case PixelFormat::I420:
        case PixelFormat::YV12:
            return 3;
        case PixelFormat::NV12:
        case PixelFormat::NV21:
            return 2;
        case PixelFormat::YUY2:
        case PixelFormat::RGB24:
        case PixelFormat::BGR24:
        case PixelFormat::RGBA:
        case PixelFormat::BGRA:
        case PixelFormat::ARGB:
            return 1;
        case PixelFormat::Unknown:
        default:
            return 0;
    }
}

[[nodiscard]] constexpr int32_t packedBytesPerPixel(PixelFormat fmt) noexcept {
    switch (fmt) {
        case PixelFormat::YUY2:
            return 2;
        case PixelFormat::RGB24:
        case PixelFormat::BGR24:
            return 3;
        case PixelFormat::RGBA:
        case PixelFormat::BGRA:
        case PixelFormat::ARGB:
            return 4;
        default:
            return 0;
    }
}

/// Computes the tightly packed (contiguous) buffer size in bytes for a raw frame.
[[nodiscard]] constexpr size_t requiredFrameBytes(PixelFormat fmt, int32_t width, int32_t height) noexcept {
    if (width <= 0 || height <= 0) {
        return 0;
    }
    const size_t w = static_cast<size_t>(width);
    const size_t h = static_cast<size_t>(height);
    const size_t chromaW = (w + 1U) / 2U;
    const size_t chromaH = (h + 1U) / 2U;

    switch (fmt) {
        case PixelFormat::I420:
        case PixelFormat::YV12:
            return w * h + 2U * chromaW * chromaH;
        case PixelFormat::NV12:
        case PixelFormat::NV21:
            return w * h + 2U * chromaW * chromaH;
        case PixelFormat::YUY2:
            return ((w + 1U) & ~size_t{1}) * 2U * h;
        case PixelFormat::RGB24:
        case PixelFormat::BGR24:
            return w * 3U * h;
        case PixelFormat::RGBA:
        case PixelFormat::BGRA:
        case PixelFormat::ARGB:
            return w * 4U * h;
        case PixelFormat::Unknown:
        default:
            return 0;
    }
}

// ---------------------------------------------------------------------------
// Non-owning Read-Only Multi-Plane Raw Video Frame View (supports custom stride)
// ---------------------------------------------------------------------------
struct RawVideoFrameView {
    std::array<const uint8_t*, 4> data{};
    std::array<int32_t, 4> stride{};
    int32_t width{0};
    int32_t height{0};
    PixelFormat format{PixelFormat::Unknown};
    int64_t pts{0};
    /// Populated when the frame resides in GPU memory (zero-copy capture/decode/render path).
    GpuFrameHandle gpu{};

    [[nodiscard]] bool isGpu() const noexcept {
        return gpu.isValid();
    }

    [[nodiscard]] bool isValid() const noexcept {
        if (width <= 0 || height <= 0) {
            return false;
        }
        if (gpu.isValid()) {
            return true;
        }
        const int32_t planes = pixelFormatPlaneCount(format);
        if (planes <= 0) {
            return false;
        }
        for (int32_t i = 0; i < planes; ++i) {
            if (data[static_cast<size_t>(i)] == nullptr || stride[static_cast<size_t>(i)] <= 0) {
                return false;
            }
        }
        return true;
    }

    [[nodiscard]] static RawVideoFrameView fromGpu(GpuFrameHandle gpuHandle,
                                                   int32_t width, int32_t height,
                                                   int64_t pts = 0) noexcept {
        RawVideoFrameView view{};
        view.width = width;
        view.height = height;
        view.format = gpuHandle.nativeFormat;
        view.pts = pts;
        view.gpu = std::move(gpuHandle);
        return view;
    }

    [[nodiscard]] static RawVideoFrameView fromI420(const uint8_t* y, int32_t strideY,
                                                    const uint8_t* u, int32_t strideU,
                                                    const uint8_t* v, int32_t strideV,
                                                    int32_t width, int32_t height,
                                                    int64_t pts = 0) noexcept {
        RawVideoFrameView view{};
        view.data = {y, u, v, nullptr};
        view.stride = {strideY, strideU, strideV, 0};
        view.width = width;
        view.height = height;
        view.format = PixelFormat::I420;
        view.pts = pts;
        return view;
    }

    [[nodiscard]] static RawVideoFrameView fromYV12(const uint8_t* y, int32_t strideY,
                                                    const uint8_t* v, int32_t strideV,
                                                    const uint8_t* u, int32_t strideU,
                                                    int32_t width, int32_t height,
                                                    int64_t pts = 0) noexcept {
        RawVideoFrameView view{};
        view.data = {y, v, u, nullptr};
        view.stride = {strideY, strideV, strideU, 0};
        view.width = width;
        view.height = height;
        view.format = PixelFormat::YV12;
        view.pts = pts;
        return view;
    }

    [[nodiscard]] static RawVideoFrameView fromNV12(const uint8_t* y, int32_t strideY,
                                                    const uint8_t* uv, int32_t strideUV,
                                                    int32_t width, int32_t height,
                                                    int64_t pts = 0) noexcept {
        RawVideoFrameView view{};
        view.data = {y, uv, nullptr, nullptr};
        view.stride = {strideY, strideUV, 0, 0};
        view.width = width;
        view.height = height;
        view.format = PixelFormat::NV12;
        view.pts = pts;
        return view;
    }

    [[nodiscard]] static RawVideoFrameView fromNV21(const uint8_t* y, int32_t strideY,
                                                    const uint8_t* vu, int32_t strideVU,
                                                    int32_t width, int32_t height,
                                                    int64_t pts = 0) noexcept {
        RawVideoFrameView view{};
        view.data = {y, vu, nullptr, nullptr};
        view.stride = {strideY, strideVU, 0, 0};
        view.width = width;
        view.height = height;
        view.format = PixelFormat::NV21;
        view.pts = pts;
        return view;
    }

    [[nodiscard]] static RawVideoFrameView fromPacked(PixelFormat format,
                                                      const uint8_t* pixels,
                                                      int32_t strideBytes,
                                                      int32_t width, int32_t height,
                                                      int64_t pts = 0) noexcept {
        RawVideoFrameView view{};
        view.data = {pixels, nullptr, nullptr, nullptr};
        view.stride = {strideBytes, 0, 0, 0};
        view.width = width;
        view.height = height;
        view.format = format;
        view.pts = pts;
        return view;
    }

    [[nodiscard]] static RawVideoFrameView fromContiguous(PixelFormat format,
                                                          const uint8_t* buffer,
                                                          int32_t width, int32_t height,
                                                          int64_t pts = 0) noexcept {
        if (buffer == nullptr || width <= 0 || height <= 0) {
            return {};
        }
        const int32_t chromaW = (width + 1) / 2;
        const int32_t chromaH = (height + 1) / 2;
        const size_t ySize = static_cast<size_t>(width) * static_cast<size_t>(height);
        const size_t uvPlaneSize = static_cast<size_t>(chromaW) * static_cast<size_t>(chromaH);

        switch (format) {
            case PixelFormat::I420:
                return fromI420(buffer, width,
                                buffer + ySize, chromaW,
                                buffer + ySize + uvPlaneSize, chromaW,
                                width, height, pts);
            case PixelFormat::YV12:
                return fromYV12(buffer, width,
                                buffer + ySize, chromaW,
                                buffer + ySize + uvPlaneSize, chromaW,
                                width, height, pts);
            case PixelFormat::NV12:
                return fromNV12(buffer, width,
                                buffer + ySize, chromaW * 2,
                                width, height, pts);
            case PixelFormat::NV21:
                return fromNV21(buffer, width,
                                buffer + ySize, chromaW * 2,
                                width, height, pts);
            case PixelFormat::YUY2:
                return fromPacked(format, buffer, ((width + 1) & ~1) * 2, width, height, pts);
            case PixelFormat::RGB24:
            case PixelFormat::BGR24:
                return fromPacked(format, buffer, width * 3, width, height, pts);
            case PixelFormat::RGBA:
            case PixelFormat::BGRA:
            case PixelFormat::ARGB:
                return fromPacked(format, buffer, width * 4, width, height, pts);
            case PixelFormat::Unknown:
            default:
                return {};
        }
    }
};

// ---------------------------------------------------------------------------
// Non-owning Writable Multi-Plane Raw Video Frame View
// ---------------------------------------------------------------------------
struct MutableRawVideoFrameView {
    std::array<uint8_t*, 4> data{};
    std::array<int32_t, 4> stride{};
    int32_t width{0};
    int32_t height{0};
    PixelFormat format{PixelFormat::Unknown};
    int64_t pts{0};

    [[nodiscard]] bool isValid() const noexcept {
        return asConstView().isValid();
    }

    [[nodiscard]] RawVideoFrameView asConstView() const noexcept {
        RawVideoFrameView view{};
        view.data = {data[0], data[1], data[2], data[3]};
        view.stride = stride;
        view.width = width;
        view.height = height;
        view.format = format;
        view.pts = pts;
        return view;
    }

    operator RawVideoFrameView() const noexcept {
        return asConstView();
    }

    [[nodiscard]] static MutableRawVideoFrameView fromI420(uint8_t* y, int32_t strideY,
                                                           uint8_t* u, int32_t strideU,
                                                           uint8_t* v, int32_t strideV,
                                                           int32_t width, int32_t height,
                                                           int64_t pts = 0) noexcept {
        MutableRawVideoFrameView view{};
        view.data = {y, u, v, nullptr};
        view.stride = {strideY, strideU, strideV, 0};
        view.width = width;
        view.height = height;
        view.format = PixelFormat::I420;
        view.pts = pts;
        return view;
    }

    [[nodiscard]] static MutableRawVideoFrameView fromYV12(uint8_t* y, int32_t strideY,
                                                           uint8_t* v, int32_t strideV,
                                                           uint8_t* u, int32_t strideU,
                                                           int32_t width, int32_t height,
                                                           int64_t pts = 0) noexcept {
        MutableRawVideoFrameView view{};
        view.data = {y, v, u, nullptr};
        view.stride = {strideY, strideV, strideU, 0};
        view.width = width;
        view.height = height;
        view.format = PixelFormat::YV12;
        view.pts = pts;
        return view;
    }

    [[nodiscard]] static MutableRawVideoFrameView fromNV12(uint8_t* y, int32_t strideY,
                                                           uint8_t* uv, int32_t strideUV,
                                                           int32_t width, int32_t height,
                                                           int64_t pts = 0) noexcept {
        MutableRawVideoFrameView view{};
        view.data = {y, uv, nullptr, nullptr};
        view.stride = {strideY, strideUV, 0, 0};
        view.width = width;
        view.height = height;
        view.format = PixelFormat::NV12;
        view.pts = pts;
        return view;
    }

    [[nodiscard]] static MutableRawVideoFrameView fromNV21(uint8_t* y, int32_t strideY,
                                                           uint8_t* vu, int32_t strideVU,
                                                           int32_t width, int32_t height,
                                                           int64_t pts = 0) noexcept {
        MutableRawVideoFrameView view{};
        view.data = {y, vu, nullptr, nullptr};
        view.stride = {strideY, strideVU, 0, 0};
        view.width = width;
        view.height = height;
        view.format = PixelFormat::NV21;
        view.pts = pts;
        return view;
    }

    [[nodiscard]] static MutableRawVideoFrameView fromPacked(PixelFormat format,
                                                             uint8_t* pixels,
                                                             int32_t strideBytes,
                                                             int32_t width, int32_t height,
                                                             int64_t pts = 0) noexcept {
        MutableRawVideoFrameView view{};
        view.data = {pixels, nullptr, nullptr, nullptr};
        view.stride = {strideBytes, 0, 0, 0};
        view.width = width;
        view.height = height;
        view.format = format;
        view.pts = pts;
        return view;
    }

    [[nodiscard]] static MutableRawVideoFrameView fromContiguous(PixelFormat format,
                                                                 uint8_t* buffer,
                                                                 int32_t width, int32_t height,
                                                                 int64_t pts = 0) noexcept {
        if (buffer == nullptr || width <= 0 || height <= 0) {
            return {};
        }
        const int32_t chromaW = (width + 1) / 2;
        const int32_t chromaH = (height + 1) / 2;
        const size_t ySize = static_cast<size_t>(width) * static_cast<size_t>(height);
        const size_t uvPlaneSize = static_cast<size_t>(chromaW) * static_cast<size_t>(chromaH);

        switch (format) {
            case PixelFormat::I420:
                return fromI420(buffer, width,
                                buffer + ySize, chromaW,
                                buffer + ySize + uvPlaneSize, chromaW,
                                width, height, pts);
            case PixelFormat::YV12:
                return fromYV12(buffer, width,
                                buffer + ySize, chromaW,
                                buffer + ySize + uvPlaneSize, chromaW,
                                width, height, pts);
            case PixelFormat::NV12:
                return fromNV12(buffer, width,
                                buffer + ySize, chromaW * 2,
                                width, height, pts);
            case PixelFormat::NV21:
                return fromNV21(buffer, width,
                                buffer + ySize, chromaW * 2,
                                width, height, pts);
            case PixelFormat::YUY2:
                return fromPacked(format, buffer, ((width + 1) & ~1) * 2, width, height, pts);
            case PixelFormat::RGB24:
            case PixelFormat::BGR24:
                return fromPacked(format, buffer, width * 3, width, height, pts);
            case PixelFormat::RGBA:
            case PixelFormat::BGRA:
            case PixelFormat::ARGB:
                return fromPacked(format, buffer, width * 4, width, height, pts);
            case PixelFormat::Unknown:
            default:
                return {};
        }
    }
};

// ---------------------------------------------------------------------------
// RAII Owning Contiguous Raw Video Frame Buffer
// ---------------------------------------------------------------------------
class RawVideoFrame {
public:
    RawVideoFrame() = default;

    [[nodiscard]] static RawVideoFrame create(PixelFormat format,
                                              int32_t width,
                                              int32_t height,
                                              int64_t pts = 0) {
        RawVideoFrame frame;
        frame.allocate(format, width, height, pts);
        return frame;
    }

    [[nodiscard]] static RawVideoFrame fromGpu(GpuFrameHandle gpuHandle,
                                               int32_t width,
                                               int32_t height,
                                               int64_t pts = 0) noexcept {
        RawVideoFrame frame;
        frame.format_ = gpuHandle.nativeFormat;
        frame.width_ = width;
        frame.height_ = height;
        frame.pts_ = pts;
        frame.gpu_ = std::move(gpuHandle);
        return frame;
    }

    bool allocate(PixelFormat format, int32_t width, int32_t height, int64_t pts = 0) {
        const size_t total = requiredFrameBytes(format, width, height);
        if (total == 0) {
            reset();
            return false;
        }
        gpu_ = {};
        storage_.assign(total, 0);
        format_ = format;
        width_ = width;
        height_ = height;
        pts_ = pts;
        return true;
    }

    void reset() noexcept {
        storage_.clear();
        gpu_ = {};
        format_ = PixelFormat::Unknown;
        width_ = 0;
        height_ = 0;
        pts_ = 0;
    }

    [[nodiscard]] bool empty() const noexcept { return storage_.empty() && !gpu_.isValid(); }
    [[nodiscard]] bool isGpu() const noexcept { return gpu_.isValid(); }
    [[nodiscard]] const GpuFrameHandle& gpu() const noexcept { return gpu_; }
    [[nodiscard]] PixelFormat format() const noexcept { return format_; }
    [[nodiscard]] int32_t width() const noexcept { return width_; }
    [[nodiscard]] int32_t height() const noexcept { return height_; }
    [[nodiscard]] int64_t pts() const noexcept { return pts_; }
    void setPts(int64_t pts) noexcept { pts_ = pts; }

    [[nodiscard]] std::span<const uint8_t> bytes() const noexcept { return storage_; }
    [[nodiscard]] std::span<uint8_t> mutableBytes() noexcept { return storage_; }

    [[nodiscard]] RawVideoFrameView view() const noexcept {
        if (gpu_.isValid()) {
            return RawVideoFrameView::fromGpu(gpu_, width_, height_, pts_);
        }
        return RawVideoFrameView::fromContiguous(format_, storage_.data(), width_, height_, pts_);
    }

    [[nodiscard]] MutableRawVideoFrameView mutableView() noexcept {
        return MutableRawVideoFrameView::fromContiguous(format_, storage_.data(), width_, height_, pts_);
    }

private:
    std::vector<uint8_t> storage_{};
    GpuFrameHandle gpu_{};
    PixelFormat format_{PixelFormat::Unknown};
    int32_t width_{0};
    int32_t height_{0};
    int64_t pts_{0};
};

// ---------------------------------------------------------------------------
// Encoded Annex-B Video Packet (shared by VideoEncoder & Compressed File Capture)
// ---------------------------------------------------------------------------
struct EncodedVideoPacket {
    /// Standard Annex-B bitstream (00 00 00 01 start codes). Keyframes include parameter sets.
    std::vector<uint8_t> data{};
    int64_t pts{0};
    int64_t dts{0};
    bool isKeyframe{false};
    VideoCodec codec{VideoCodec::H264};

    [[nodiscard]] VideoFrameView asFrameView(int32_t uid = 0) const noexcept {
        return VideoFrameView{
            .data = data,
            .pts = pts,
            .isKeyframe = isKeyframe,
            .codec = codec,
            .uid = uid,
        };
    }
};

} // namespace fluxrtc
