//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-14
//
#pragma once

#if defined(_WIN32)

#include <fluxrtc/types.hpp>
#include <fluxrtc/video_capture.hpp>

#include <cstdint>
#include <functional>
#include <memory>
#include <string_view>
#include <vector>

namespace fluxrtc::detail {

/// Enumerates Windows video capture cameras via Media Foundation.
[[nodiscard]] std::vector<VideoDeviceInfo> enumerateWinMfCameraDevices();

/// Windows Media Foundation camera capturer with IMFDXGIDeviceManager zero-copy support.
/// When the camera/driver delivers IMFDXGIBuffer surfaces, emits zero-copy D3D11Texture frames;
/// otherwise delivers CPU memory frames without extra copies.
/// If MF cannot open the device, VideoCapture automatically falls back to DirectShow (dshow).
class WinMfCameraCapturer {
public:
    using FrameHandler = std::function<void(const RawVideoFrameView& frame, int64_t ptsUs)>;

    WinMfCameraCapturer();
    ~WinMfCameraCapturer();

    WinMfCameraCapturer(const WinMfCameraCapturer&) = delete;
    WinMfCameraCapturer& operator=(const WinMfCameraCapturer&) = delete;

    [[nodiscard]] Status open(const VideoCaptureConfig& config);
    [[nodiscard]] Status start(FrameHandler onFrame);
    void stop() noexcept;
    void close() noexcept;

    [[nodiscard]] bool isOpen() const noexcept;
    [[nodiscard]] std::string_view backendName() const noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace fluxrtc::detail

#endif // defined(_WIN32)
