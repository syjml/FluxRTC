//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-14
//
#pragma once

#include <fluxrtc/export.hpp>
#include <fluxrtc/types.hpp>
#include <fluxrtc/video_frame.hpp>

#include <cstdint>
#include <memory>
#include <string_view>

namespace fluxrtc {

// ---------------------------------------------------------------------------
// Multi-Backend Hardware Video Renderer (D3D11 / OpenGL / Metal)
// Supports zero-copy GPU texture rendering as well as CPU raw frame fallback.
// ---------------------------------------------------------------------------
enum class VideoRendererBackend : int32_t {
    Default = 0, // Platform default (Windows: D3D11; Apple: Metal; Linux: OpenGL)
    D3D11   = 1, // Windows Direct3D 11 SwapChain + VideoProcessor (zero-copy D3D11Texture)
    OpenGL  = 2, // OpenGL 3.3+ (Windows WGL + WGL_NV_DX_interop2 zero-copy; CPU YUV/RGB shaders)
    Metal   = 3  // Apple Metal CAMetalLayer (zero-copy CVPixelBuffer via CVMetalTextureCache)
};

enum class RenderScaleMode : int32_t {
    AspectFit  = 0, // Preserve aspect ratio with black letterbox/pillarbox bars
    AspectFill = 1, // Preserve aspect ratio, center-crop overflow
    Stretch    = 2  // Stretch to fill the entire viewport
};

struct VideoRendererConfig {
    /// Rendering backend selection. Explicit D3D11 / OpenGL / Metal never silently fall back.
    VideoRendererBackend backend{VideoRendererBackend::Default};
    /// Native window handle (Windows: HWND; macOS: NSView* or CAMetalLayer*; Linux: X11 Window).
    uintptr_t nativeWindow{0};
    /// Initial viewport width in pixels (0 = auto-detect from native window).
    int32_t viewportWidth{0};
    /// Initial viewport height in pixels (0 = auto-detect from native window).
    int32_t viewportHeight{0};
    RenderScaleMode scaleMode{RenderScaleMode::AspectFit};
    bool vsync{true};
};

class FLUX_API VideoRenderer {
public:
    VideoRenderer();
    ~VideoRenderer();

    VideoRenderer(const VideoRenderer&) = delete;
    VideoRenderer& operator=(const VideoRenderer&) = delete;
    VideoRenderer(VideoRenderer&&) noexcept;
    VideoRenderer& operator=(VideoRenderer&&) noexcept;

    [[nodiscard]] Status open(const VideoRendererConfig& config);
    void close() noexcept;

    /// Resizes swapchain / viewport (call when the host window is resized).
    [[nodiscard]] Status resize(int32_t width, int32_t height);

    /// Renders a GPU zero-copy frame or CPU raw frame directly to the configured window.
    [[nodiscard]] Status render(const RawVideoFrameView& frame);

    [[nodiscard]] bool isOpen() const noexcept;
    [[nodiscard]] std::string_view activeBackendName() const noexcept;
    /// Returns true if the most recent frame was rendered via GPU zero-copy path.
    [[nodiscard]] bool isZeroCopyActive() const noexcept;
    [[nodiscard]] const VideoRendererConfig& config() const noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace fluxrtc
