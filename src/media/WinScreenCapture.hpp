//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-14
//
#pragma once

#if defined(_WIN32)

#include <fluxrtc/video_capture.hpp>

#include <cstdint>
#include <functional>
#include <memory>
#include <string_view>
#include <vector>

namespace fluxrtc::detail {

/// Enumerates active Windows display monitors as VideoSourceType::Screen devices.
[[nodiscard]] std::vector<VideoDeviceInfo> enumerateWinScreenDevices();

/// Internal interface for native Windows desktop/window capture backends (WGC / DXGI / GDI).
class WinScreenCapturer {
public:
    using FrameHandler = std::function<void(const RawVideoFrameView& frame, int64_t ptsUs)>;

    virtual ~WinScreenCapturer() = default;

    [[nodiscard]] virtual Status open(const VideoCaptureConfig& config) = 0;
    [[nodiscard]] virtual Status start(FrameHandler onFrame) = 0;
    virtual void stop() noexcept = 0;
    virtual void close() noexcept = 0;
    [[nodiscard]] virtual std::string_view backendName() const noexcept = 0;
};

/// Creates a native Windows screen capturer for the requested backend enum.
/// When `backend` is explicitly WGC, DXGI, or GDI, strictly opens that backend without fallback.
/// When `backend` is Default, tries WGC -> DXGI -> GDI in order.
[[nodiscard]] Status openWinScreenCapturer(const VideoCaptureConfig& config,
                                           std::unique_ptr<WinScreenCapturer>& outCapturer);

} // namespace fluxrtc::detail

#endif // defined(_WIN32)
