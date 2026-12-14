//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-14
//
#pragma once

#include <fluxrtc/video_renderer.hpp>

#include <cstdint>
#include <memory>
#include <string_view>

namespace fluxrtc::detail {

class VideoRendererBackendImpl {
public:
    virtual ~VideoRendererBackendImpl() = default;

    [[nodiscard]] virtual Status open(const VideoRendererConfig& config) = 0;
    virtual void close() noexcept = 0;
    [[nodiscard]] virtual Status resize(int32_t width, int32_t height) = 0;
    [[nodiscard]] virtual Status render(const RawVideoFrameView& frame) = 0;

    [[nodiscard]] virtual std::string_view backendName() const noexcept = 0;
    [[nodiscard]] virtual bool isZeroCopyActive() const noexcept = 0;
};

#if defined(_WIN32)
[[nodiscard]] std::unique_ptr<VideoRendererBackendImpl> createWinD3D11Renderer();
[[nodiscard]] std::unique_ptr<VideoRendererBackendImpl> createWinOpenGLRenderer();
#elif defined(__APPLE__)
[[nodiscard]] std::unique_ptr<VideoRendererBackendImpl> createAppleMetalRenderer();
#endif

} // namespace fluxrtc::detail
