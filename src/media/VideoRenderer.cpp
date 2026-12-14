//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-14
//
#include <fluxrtc/video_renderer.hpp>

#include "VideoRendererBackend.hpp"

#include <string>

namespace fluxrtc {

struct VideoRenderer::Impl {
    VideoRendererConfig config{};
    std::unique_ptr<detail::VideoRendererBackendImpl> backend{};
    bool opened{false};

    void closeAll() noexcept {
        if (backend) {
            backend->close();
            backend.reset();
        }
        opened = false;
    }
};

VideoRenderer::VideoRenderer() : impl_(std::make_unique<Impl>()) {}
VideoRenderer::~VideoRenderer() { close(); }
VideoRenderer::VideoRenderer(VideoRenderer&&) noexcept = default;
VideoRenderer& VideoRenderer::operator=(VideoRenderer&&) noexcept = default;

Status VideoRenderer::open(const VideoRendererConfig& config) {
    close();

    if (config.nativeWindow == 0) {
        return Status::Error(-1, "VideoRenderer requires a non-null nativeWindow handle");
    }

    auto tryCreate = [&](VideoRendererBackend b, Status& err) -> std::unique_ptr<detail::VideoRendererBackendImpl> {
        std::unique_ptr<detail::VideoRendererBackendImpl> impl;
        switch (b) {
            case VideoRendererBackend::D3D11:
#if defined(_WIN32)
                impl = detail::createWinD3D11Renderer();
#else
                err = Status::Error(-1, "VideoRendererBackend::D3D11 is only supported on Windows");
                return nullptr;
#endif
                break;
            case VideoRendererBackend::OpenGL:
#if defined(_WIN32)
                impl = detail::createWinOpenGLRenderer();
#else
                err = Status::Error(-1, "VideoRendererBackend::OpenGL is not yet implemented on this platform");
                return nullptr;
#endif
                break;
            case VideoRendererBackend::Metal:
#if defined(__APPLE__)
                impl = detail::createAppleMetalRenderer();
#else
                err = Status::Error(-1, "VideoRendererBackend::Metal is only supported on Apple platforms");
                return nullptr;
#endif
                break;
            case VideoRendererBackend::Default:
            default:
                err = Status::Error(-1, "Unsupported VideoRendererBackend enum value");
                return nullptr;
        }
        if (!impl) {
            err = Status::Error(-1, "Failed to instantiate video renderer backend");
            return nullptr;
        }
        err = impl->open(config);
        if (!err.ok()) {
            return nullptr;
        }
        return impl;
    };

    // Strict mode: honor user's explicit backend enum without silent fallback.
    if (config.backend != VideoRendererBackend::Default) {
        Status err{};
        auto b = tryCreate(config.backend, err);
        if (!b) {
            return err;
        }
        impl_->backend = std::move(b);
        impl_->config = config;
        impl_->opened = true;
        return Status::Ok();
    }

    // Platform Default selection
#if defined(_WIN32)
    Status d3dErr{};
    if (auto b = tryCreate(VideoRendererBackend::D3D11, d3dErr)) {
        impl_->backend = std::move(b);
        impl_->config = config;
        impl_->opened = true;
        return Status::Ok();
    }
    Status glErr{};
    if (auto b = tryCreate(VideoRendererBackend::OpenGL, glErr)) {
        impl_->backend = std::move(b);
        impl_->config = config;
        impl_->opened = true;
        return Status::Ok();
    }
    return Status::Error(-1, "All Windows video renderer backends failed (D3D11: " + d3dErr.message +
                                 "; OpenGL: " + glErr.message + ")");
#elif defined(__APPLE__)
    Status metalErr{};
    if (auto b = tryCreate(VideoRendererBackend::Metal, metalErr)) {
        impl_->backend = std::move(b);
        impl_->config = config;
        impl_->opened = true;
        return Status::Ok();
    }
    return metalErr;
#else
    return Status::Error(-1, "No native VideoRenderer backend available on this platform");
#endif
}

void VideoRenderer::close() noexcept {
    if (impl_) {
        impl_->closeAll();
    }
}

Status VideoRenderer::resize(int32_t width, int32_t height) {
    if (!isOpen()) {
        return Status::Error(-1, "VideoRenderer is not open");
    }
    if (width <= 0 || height <= 0) {
        return Status::Error(-1, "VideoRenderer::resize requires positive width and height");
    }
    impl_->config.viewportWidth = width;
    impl_->config.viewportHeight = height;
    return impl_->backend->resize(width, height);
}

Status VideoRenderer::render(const RawVideoFrameView& frame) {
    if (!isOpen()) {
        return Status::Error(-1, "VideoRenderer is not open");
    }
    if (!frame.isValid()) {
        return Status::Error(-1, "VideoRenderer::render received an invalid RawVideoFrameView");
    }
    return impl_->backend->render(frame);
}

bool VideoRenderer::isOpen() const noexcept {
    return impl_ && impl_->opened && impl_->backend != nullptr;
}

std::string_view VideoRenderer::activeBackendName() const noexcept {
    return isOpen() ? impl_->backend->backendName() : std::string_view{};
}

bool VideoRenderer::isZeroCopyActive() const noexcept {
    return isOpen() && impl_->backend->isZeroCopyActive();
}

const VideoRendererConfig& VideoRenderer::config() const noexcept {
    static const VideoRendererConfig kEmpty{};
    return impl_ ? impl_->config : kEmpty;
}

} // namespace fluxrtc
