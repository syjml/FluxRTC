//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#pragma once

#include <fluxrtc/export.hpp>
#include <fluxrtc/types.hpp>
#include <fluxrtc/video_frame.hpp>

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace fluxrtc {

// ---------------------------------------------------------------------------
// Video Capture Source Types, Device Enumeration & Configuration
// ---------------------------------------------------------------------------
enum class VideoSourceType : int32_t {
    Camera    = 0, // Physical/virtual camera via platform backend (avfoundation/dshow/v4l2)
    Screen    = 1, // Desktop/display/window capture (Windows: WGC/DXGI/GDI; macOS: avfoundation; Linux: x11grab)
    FileOrUrl = 2, // Local media file or stream URL via FFmpeg avformat
    Synthetic = 3  // Built-in animated test pattern generator (zero hardware required)
};

enum class ScreenCaptureBackend : int32_t {
    Default = 0, // Platform default (Windows: WGC -> DXGI -> GDI; macOS: avfoundation; Linux: x11grab)
    WGC     = 1, // Windows Graphics Capture API (Windows 10 1903+, zero-copy D3D11 GPU texture)
    DXGI    = 2, // Windows DXGI Desktop Duplication API (Windows 8+, zero-copy D3D11 GPU texture)
    GDI     = 3  // Windows native GDI BitBlt / PrintWindow capture (CPU BGRA)
};

/// Data representation delivered by VideoCapture.
enum class CaptureDataType : int32_t {
    Auto       = 0, // Automatic: RawFrame for Camera/Screen/Synthetic/raw pixel files; Compressed passthrough for MP4/H.264/H.265 containers
    RawFrame   = 1, // Uncompressed raw frame (GPU zero-copy texture or CPU YUV/RGB) -> encode before sending
    Compressed = 2  // Already-encoded Annex-B bitstream (H.264/H.265) -> demux passthrough without re-encoding
};

/// Unified payload passed to VideoCapture::DataCallback for both raw frames and compressed packets.
struct CapturedVideoData {
    CaptureDataType type{CaptureDataType::RawFrame};
    /// Valid when type == CaptureDataType::RawFrame (may be GPU zero-copy texture or CPU planes).
    RawVideoFrameView rawFrame{};
    /// Valid when type == CaptureDataType::Compressed (standard 4-byte Annex-B packet, ready for PeerConnection::sendVideo).
    const EncodedVideoPacket* packet{nullptr};

    [[nodiscard]] bool isRawFrame() const noexcept { return type == CaptureDataType::RawFrame; }
    [[nodiscard]] bool isCompressed() const noexcept { return type == CaptureDataType::Compressed && packet != nullptr; }
};

struct VideoDeviceInfo {
    std::string id{};
    std::string name{};
    VideoSourceType sourceType{VideoSourceType::Camera};
    bool isDefault{false};
    /// Zero-based display index when sourceType == VideoSourceType::Screen (-1 otherwise).
    int32_t screenIndex{-1};
};

struct VideoCaptureConfig {
    VideoSourceType sourceType{VideoSourceType::Camera};
    /// Platform camera device index/identifier (empty = default camera), or file path/URL for FileOrUrl.
    /// For Screen capture, use `screenIndex` (defaults to 0) instead of setting `deviceId`.
    std::string deviceId{};
    int32_t width{1280};
    int32_t height{720};
    int32_t fps{30};
    PixelFormat outputFormat{PixelFormat::I420};
    Rotation rotation{Rotation::None};
    /// Optional explicit FFmpeg input format name (e.g. "avfoundation", "dshow", "gdigrab", "v4l2").
    /// When non-empty, takes precedence over native backends.
    std::string inputFormatOverride{};
    bool captureCursor{true};
    bool loopFile{true};
    /// Screen capture backend selection (effective when sourceType == VideoSourceType::Screen
    /// and inputFormatOverride is empty). Explicit WGC/DXGI/GDI never silently fall back.
    ScreenCaptureBackend screenBackend{ScreenCaptureBackend::Default};
    /// Zero-based display screen index to capture when sourceType == VideoSourceType::Screen (defaults to 0).
    int32_t screenIndex{0};
    /// Optional native window handle (HWND on Windows, 0 = monitor capture; supported by WGC/GDI).
    uintptr_t windowHandle{0};
    /// When using WGC on Windows 11+, request hiding the yellow capture border if permitted by OS.
    bool hideCaptureBorder{true};
    /// Output data type for FileOrUrl sources (Auto = compressed passthrough for MP4/H.264/H.265,
    /// RawFrame for raw pixel files like .yuv/.nv12/.rgba; set RawFrame to force decoding compressed files).
    CaptureDataType dataType{CaptureDataType::Auto};
    /// Source pixel format when reading an unframed raw pixel file (e.g. .yuv/.nv12/.rgba/.bgra).
    /// Leave Unknown to auto-detect from file extension.
    PixelFormat rawFileFormat{PixelFormat::Unknown};
    /// Source dimensions of an unframed raw pixel file (0 = use `width` / `height`).
    int32_t rawFileWidth{0};
    int32_t rawFileHeight{0};
};

// ---------------------------------------------------------------------------
// Modern C++20 Video Capture (Camera / Screen / File / Synthetic)
//   - Windows Screen (WGC/DXGI) & Camera (Media Foundation DXGI): automatic zero-copy GPU textures
//   - Compressed files (MP4/MKV/FLV/H.264/H.265): demux passthrough without decode/re-encode
//   - Raw pixel files (YUV/NV12/RGBA/BGRA): raw frame reader ready for encoding
// ---------------------------------------------------------------------------
class FLUX_API VideoCapture {
public:
    using FrameCallback  = std::function<void(const RawVideoFrameView&)>;
    using PacketCallback = std::function<void(const EncodedVideoPacket&)>;
    using DataCallback   = std::function<void(const CapturedVideoData&)>;

    VideoCapture();
    ~VideoCapture();

    VideoCapture(const VideoCapture&) = delete;
    VideoCapture& operator=(const VideoCapture&) = delete;
    VideoCapture(VideoCapture&&) noexcept;
    VideoCapture& operator=(VideoCapture&&) noexcept;

    /// Enumerates available video capture devices (cameras and screens) on the host.
    [[nodiscard]] static std::vector<VideoDeviceInfo> enumerateDevices();

    [[nodiscard]] Status open(const VideoCaptureConfig& config);
    /// Starts capture delivering uncompressed raw frames (requires resolvedDataType() == RawFrame;
    /// if a compressed file was opened with Auto, switches to decoded RawFrame output cleanly).
    [[nodiscard]] Status start(FrameCallback onFrame);
    /// Starts capture delivering compressed Annex-B packets directly (requires resolvedDataType() == Compressed).
    [[nodiscard]] Status start(PacketCallback onPacket);
    /// Starts capture with a unified callback handling both RawFrame and Compressed data types.
    [[nodiscard]] Status start(DataCallback onData);
    void stop() noexcept;
    void close() noexcept;

    [[nodiscard]] bool isOpen() const noexcept;
    [[nodiscard]] bool isRunning() const noexcept;
    [[nodiscard]] std::string_view activeBackendName() const noexcept;
    /// Returns the resolved output data type (RawFrame or Compressed) after open().
    [[nodiscard]] CaptureDataType resolvedDataType() const noexcept;
    /// Returns the encoded codec (H264/H265) when resolvedDataType() == Compressed.
    [[nodiscard]] VideoCodec compressedCodec() const noexcept;
    [[nodiscard]] const VideoCaptureConfig& config() const noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace fluxrtc
