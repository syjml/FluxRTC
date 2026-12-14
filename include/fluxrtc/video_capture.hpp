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
    WGC     = 1, // Windows Graphics Capture API (Windows 10 1903+, supports monitors and windows)
    DXGI    = 2, // Windows DXGI Desktop Duplication API (Windows 8+, monitors only)
    GDI     = 3  // Windows native GDI BitBlt / PrintWindow capture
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
    /// When non-empty, takes precedence over `screenBackend`.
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
};

// ---------------------------------------------------------------------------
// Modern C++20 Video Capture (Camera / Screen / File / Synthetic -> RawVideoFrameView)
// ---------------------------------------------------------------------------
class FLUX_API VideoCapture {
public:
    using FrameCallback = std::function<void(const RawVideoFrameView&)>;

    VideoCapture();
    ~VideoCapture();

    VideoCapture(const VideoCapture&) = delete;
    VideoCapture& operator=(const VideoCapture&) = delete;
    VideoCapture(VideoCapture&&) noexcept;
    VideoCapture& operator=(VideoCapture&&) noexcept;

    /// Enumerates available video capture devices (cameras and screens) on the host.
    [[nodiscard]] static std::vector<VideoDeviceInfo> enumerateDevices();

    [[nodiscard]] Status open(const VideoCaptureConfig& config);
    [[nodiscard]] Status start(FrameCallback onFrame);
    void stop() noexcept;
    void close() noexcept;

    [[nodiscard]] bool isOpen() const noexcept;
    [[nodiscard]] bool isRunning() const noexcept;
    [[nodiscard]] std::string_view activeBackendName() const noexcept;
    [[nodiscard]] const VideoCaptureConfig& config() const noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace fluxrtc
