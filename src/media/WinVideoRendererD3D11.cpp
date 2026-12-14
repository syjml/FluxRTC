//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-14
//
#if defined(_WIN32)

#include "VideoRendererBackend.hpp"
#include "WinD3D11Context.hpp"

#include <fluxrtc/video_converter.hpp>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>

namespace fluxrtc::detail {

namespace {

using Microsoft::WRL::ComPtr;

std::string hrStr(HRESULT hr) {
    char buf[32]{};
    std::snprintf(buf, sizeof(buf), "0x%08lX", static_cast<unsigned long>(hr));
    return std::string(buf);
}

void computeRenderRects(int32_t srcW, int32_t srcH,
                        int32_t vpW, int32_t vpH,
                        RenderScaleMode mode,
                        RECT& outSrcRect,
                        RECT& outDstRect) noexcept {
    outSrcRect = {0, 0, srcW, srcH};
    outDstRect = {0, 0, vpW, vpH};
    if (srcW <= 0 || srcH <= 0 || vpW <= 0 || vpH <= 0 || mode == RenderScaleMode::Stretch) {
        return;
    }

    const double srcAspect = static_cast<double>(srcW) / static_cast<double>(srcH);
    const double vpAspect = static_cast<double>(vpW) / static_cast<double>(vpH);

    if (mode == RenderScaleMode::AspectFit) {
        if (srcAspect > vpAspect) {
            const int32_t h = std::max(1, static_cast<int32_t>(vpW / srcAspect));
            const int32_t y = (vpH - h) / 2;
            outDstRect = {0, y, vpW, y + h};
        } else {
            const int32_t w = std::max(1, static_cast<int32_t>(vpH * srcAspect));
            const int32_t x = (vpW - w) / 2;
            outDstRect = {x, 0, x + w, vpH};
        }
    } else if (mode == RenderScaleMode::AspectFill) {
        if (srcAspect > vpAspect) {
            const int32_t cropW = std::max(1, static_cast<int32_t>(srcH * vpAspect));
            const int32_t x = (srcW - cropW) / 2;
            outSrcRect = {x, 0, x + cropW, srcH};
        } else {
            const int32_t cropH = std::max(1, static_cast<int32_t>(srcW / vpAspect));
            const int32_t y = (srcH - cropH) / 2;
            outSrcRect = {0, y, srcW, y + cropH};
        }
    }
}

class WinD3D11VideoRenderer final : public VideoRendererBackendImpl {
public:
    ~WinD3D11VideoRenderer() override { close(); }

    std::string_view backendName() const noexcept override { return "d3d11"; }
    bool isZeroCopyActive() const noexcept override { return zeroCopyActive_; }

    Status open(const VideoRendererConfig& config) override {
        close();

        HWND hwnd = reinterpret_cast<HWND>(config.nativeWindow);
        if (!hwnd || !IsWindow(hwnd)) {
            return Status::Error(-1, "D3D11 VideoRenderer requires a valid Win32 HWND");
        }

        auto& sharedD3D = SharedD3D11Context::instance();
        if (auto st = sharedD3D.ensure(); !st) {
            return st;
        }
        device_ = sharedD3D.device();
        context_ = sharedD3D.context();

        int32_t vpW = config.viewportWidth;
        int32_t vpH = config.viewportHeight;
        if (vpW <= 0 || vpH <= 0) {
            RECT rc{};
            if (GetClientRect(hwnd, &rc)) {
                vpW = std::max<int32_t>(1, rc.right - rc.left);
                vpH = std::max<int32_t>(1, rc.bottom - rc.top);
            } else {
                vpW = 640;
                vpH = 360;
            }
        }

        ComPtr<IDXGIDevice> dxgiDevice;
        HRESULT hr = device_.As(&dxgiDevice);
        if (FAILED(hr) || !dxgiDevice) {
            close();
            return Status::Error(static_cast<int>(hr), "D3D11 renderer QI(IDXGIDevice) failed");
        }
        ComPtr<IDXGIAdapter> adapter;
        hr = dxgiDevice->GetAdapter(&adapter);
        if (FAILED(hr) || !adapter) {
            close();
            return Status::Error(static_cast<int>(hr), "D3D11 renderer GetAdapter failed");
        }
        ComPtr<IDXGIFactory2> factory2;
        hr = adapter->GetParent(IID_PPV_ARGS(&factory2));
        if (FAILED(hr) || !factory2) {
            close();
            return Status::Error(static_cast<int>(hr), "D3D11 renderer GetParent(IDXGIFactory2) failed");
        }

        DXGI_SWAP_CHAIN_DESC1 scDesc{};
        scDesc.Width = static_cast<UINT>(vpW);
        scDesc.Height = static_cast<UINT>(vpH);
        scDesc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        scDesc.SampleDesc.Count = 1;
        scDesc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        scDesc.BufferCount = 2;
        scDesc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
        scDesc.Scaling = DXGI_SCALING_STRETCH;
        scDesc.AlphaMode = DXGI_ALPHA_MODE_IGNORE;

        hr = factory2->CreateSwapChainForHwnd(device_.Get(), hwnd, &scDesc, nullptr, nullptr, &swapChain_);
        if (FAILED(hr) || !swapChain_) {
            // Fallback for older OS / RDP sessions without Flip Model support
            scDesc.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
            scDesc.BufferCount = 1;
            hr = factory2->CreateSwapChainForHwnd(device_.Get(), hwnd, &scDesc, nullptr, nullptr, &swapChain_);
        }
        if (FAILED(hr) || !swapChain_) {
            close();
            return Status::Error(static_cast<int>(hr),
                                 "D3D11 CreateSwapChainForHwnd failed: " + hrStr(hr));
        }

        factory2->MakeWindowAssociation(hwnd, DXGI_MWA_NO_ALT_ENTER);

        config_ = config;
        hwnd_ = hwnd;
        vpW_ = vpW;
        vpH_ = vpH;
        zeroCopyActive_ = false;
        return Status::Ok();
    }

    void close() noexcept override {
        processor_.reset();
        uploadTex_.Reset();
        uploadW_ = 0;
        uploadH_ = 0;
        cpuBgraScratch_.reset();
        backBufferCpu_.reset();
        swapChain_.Reset();
        context_.Reset();
        device_.Reset();
        hwnd_ = nullptr;
        vpW_ = 0;
        vpH_ = 0;
        zeroCopyActive_ = false;
    }

    Status resize(int32_t width, int32_t height) override {
        if (!swapChain_) {
            return Status::Error(-1, "D3D11 renderer swapchain not initialized");
        }
        if (width <= 0 || height <= 0) {
            return Status::Error(-1, "Invalid D3D11 resize dimensions");
        }
        if (width == vpW_ && height == vpH_) {
            return Status::Ok();
        }
        processor_.reset();
        const HRESULT hr = swapChain_->ResizeBuffers(
            0, static_cast<UINT>(width), static_cast<UINT>(height), DXGI_FORMAT_UNKNOWN, 0);
        if (FAILED(hr)) {
            return Status::Error(static_cast<int>(hr), "D3D11 ResizeBuffers failed: " + hrStr(hr));
        }
        vpW_ = width;
        vpH_ = height;
        return Status::Ok();
    }

    Status render(const RawVideoFrameView& frame) override {
        if (!swapChain_ || !device_ || !context_) {
            return Status::Error(-1, "D3D11 renderer is not open");
        }

        // Auto-track window client size changes if viewport wasn't explicitly locked
        if (hwnd_ && IsWindow(hwnd_)) {
            RECT rc{};
            if (GetClientRect(hwnd_, &rc)) {
                const int32_t cw = rc.right - rc.left;
                const int32_t ch = rc.bottom - rc.top;
                if (cw > 0 && ch > 0 && (cw != vpW_ || ch != vpH_)) {
                    (void)resize(cw, ch);
                }
            }
        }

        ComPtr<ID3D11Texture2D> backBuffer;
        HRESULT hr = swapChain_->GetBuffer(0, IID_PPV_ARGS(&backBuffer));
        if (FAILED(hr) || !backBuffer) {
            return Status::Error(static_cast<int>(hr), "D3D11 GetBuffer(0) failed: " + hrStr(hr));
        }

        ComPtr<ID3D11Texture2D> srcTex;
        uint32_t srcSlice = 0;

        if (frame.isGpu() && frame.gpu.type == FrameMemoryType::D3D11Texture) {
            // True zero-copy GPU path: D3D11VA decode texture array slice or WGC/DXGI texture -> BackBuffer
            if (auto st = resolveD3D11TextureOnDevice(frame.gpu, device_.Get(), srcTex, srcSlice); !st) {
                return st;
            }
            zeroCopyActive_ = true;
        } else {
            // CPU frame fallback: convert to BGRA & upload to dynamic D3D11 texture
            if (auto st = uploadCpuFrame(frame); !st) {
                return st;
            }
            srcTex = uploadTex_;
            srcSlice = 0;
            zeroCopyActive_ = false;
        }

        RECT srcRect{};
        RECT dstRect{};
        computeRenderRects(frame.width, frame.height, vpW_, vpH_, config_.scaleMode, srcRect, dstRect);

        Status blitSt = processor_.process(
            device_.Get(), context_.Get(),
            srcTex.Get(), srcSlice, frame.width, frame.height,
            backBuffer.Get(), vpW_, vpH_,
            &dstRect, &srcRect, Rotation::None);
        if (!blitSt.ok()) {
            // Fallback when ID3D11VideoProcessor is unavailable (e.g. WARP software adapter):
            // scale/letterbox into a vpW_ x vpH_ BGRA CPU buffer and upload directly to the back buffer.
            RawVideoFrame cpuSrc;
            RawVideoFrameView srcView = frame;
            if (frame.isGpu()) {
                if (auto dlSt = downloadD3D11TextureToCpu(
                        frame.gpu, frame.width, frame.height, PixelFormat::BGRA, cpuSrc); !dlSt) {
                    return dlSt;
                }
                srcView = cpuSrc.view();
            }

            D3D11_TEXTURE2D_DESC bbDesc{};
            backBuffer->GetDesc(&bbDesc);
            const int32_t bbW = static_cast<int32_t>(bbDesc.Width);
            const int32_t bbH = static_cast<int32_t>(bbDesc.Height);
            if (backBufferCpu_.width() != bbW || backBufferCpu_.height() != bbH ||
                backBufferCpu_.format() != PixelFormat::BGRA) {
                backBufferCpu_.allocate(PixelFormat::BGRA, bbW, bbH, 0);
            }
            if (auto scaleSt = VideoConverter::convertAndScale(srcView, backBufferCpu_.mutableView()); !scaleSt) {
                return scaleSt;
            }
            if (auto upSt = uploadCpuFrame(backBufferCpu_.view()); !upSt) {
                return upSt;
            }
            context_->CopyResource(backBuffer.Get(), uploadTex_.Get());
            zeroCopyActive_ = false;
        }

        hr = swapChain_->Present(config_.vsync ? 1 : 0, 0);
        if (FAILED(hr) && hr != DXGI_STATUS_OCCLUDED) {
            return Status::Error(static_cast<int>(hr), "D3D11 Present failed: " + hrStr(hr));
        }
        return Status::Ok();
    }

private:
    Status uploadCpuFrame(const RawVideoFrameView& frame) {
        if (!uploadTex_ || uploadW_ != frame.width || uploadH_ != frame.height) {
            uploadTex_.Reset();
            D3D11_TEXTURE2D_DESC desc{};
            desc.Width = static_cast<UINT>(frame.width);
            desc.Height = static_cast<UINT>(frame.height);
            desc.MipLevels = 1;
            desc.ArraySize = 1;
            desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
            desc.SampleDesc.Count = 1;
            desc.Usage = D3D11_USAGE_DEFAULT;
            desc.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
            const HRESULT hr = device_->CreateTexture2D(&desc, nullptr, &uploadTex_);
            if (FAILED(hr) || !uploadTex_) {
                return Status::Error(static_cast<int>(hr), "D3D11 CreateTexture2D(upload) failed");
            }
            uploadW_ = frame.width;
            uploadH_ = frame.height;
        }

        const RawVideoFrameView* bgraSrc = &frame;
        if (frame.format != PixelFormat::BGRA) {
            if (cpuBgraScratch_.width() != frame.width || cpuBgraScratch_.height() != frame.height ||
                cpuBgraScratch_.format() != PixelFormat::BGRA) {
                cpuBgraScratch_.allocate(PixelFormat::BGRA, frame.width, frame.height, frame.pts);
            }
            if (auto st = VideoConverter::convert(frame, cpuBgraScratch_.mutableView()); !st) {
                return st;
            }
            bgraSrc = nullptr;
        }

        const RawVideoFrameView view = bgraSrc ? *bgraSrc : cpuBgraScratch_.view();
        context_->UpdateSubresource(uploadTex_.Get(), 0, nullptr,
                                    view.data[0], static_cast<UINT>(view.stride[0]), 0);
        return Status::Ok();
    }

    VideoRendererConfig config_{};
    HWND hwnd_{nullptr};
    int32_t vpW_{0};
    int32_t vpH_{0};
    bool zeroCopyActive_{false};

    ComPtr<ID3D11Device> device_{};
    ComPtr<ID3D11DeviceContext> context_{};
    ComPtr<IDXGISwapChain1> swapChain_{};
    D3D11VideoProcessor processor_{};

    ComPtr<ID3D11Texture2D> uploadTex_{};
    int32_t uploadW_{0};
    int32_t uploadH_{0};
    RawVideoFrame cpuBgraScratch_{};
    RawVideoFrame backBufferCpu_{};
};

} // namespace

std::unique_ptr<VideoRendererBackendImpl> createWinD3D11Renderer() {
    return std::make_unique<WinD3D11VideoRenderer>();
}

} // namespace fluxrtc::detail

#endif // defined(_WIN32)
