//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-14
//
#if defined(_WIN32)

#include "WinD3D11Context.hpp"

#include <fluxrtc/video_converter.hpp>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace fluxrtc::detail {

namespace {

using Microsoft::WRL::ComPtr;

std::string hrHex(HRESULT hr) {
    char buf[32]{};
    std::snprintf(buf, sizeof(buf), "0x%08lX", static_cast<unsigned long>(hr));
    return std::string(buf);
}

D3D11_VIDEO_PROCESSOR_ROTATION toD3D11Rotation(Rotation rot) noexcept {
    switch (rot) {
        case Rotation::Rotate90:  return D3D11_VIDEO_PROCESSOR_ROTATION_90;
        case Rotation::Rotate180: return D3D11_VIDEO_PROCESSOR_ROTATION_180;
        case Rotation::Rotate270: return D3D11_VIDEO_PROCESSOR_ROTATION_270;
        case Rotation::None:
        default:                  return D3D11_VIDEO_PROCESSOR_ROTATION_IDENTITY;
    }
}

} // namespace

// ===========================================================================
// SharedD3D11Context
// ===========================================================================
SharedD3D11Context& SharedD3D11Context::instance() {
    // Intentionally leaked process-lifetime singleton: releasing ID3D11Device/DXGI COM objects
    // during DLL_PROCESS_DETACH under the Windows loader lock can deadlock or terminate teardown.
    static auto* ctx = new SharedD3D11Context();
    return *ctx;
}

Status SharedD3D11Context::ensure() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (device_ && context_) {
        return Status::Ok();
    }

    static constexpr D3D_FEATURE_LEVEL kLevels[] = {
        D3D_FEATURE_LEVEL_11_1,
        D3D_FEATURE_LEVEL_11_0,
        D3D_FEATURE_LEVEL_10_1,
        D3D_FEATURE_LEVEL_10_0,
    };

    D3D_FEATURE_LEVEL actualLevel{};
    UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT | D3D11_CREATE_DEVICE_VIDEO_SUPPORT;
    HRESULT hr = D3D11CreateDevice(
        nullptr,
        D3D_DRIVER_TYPE_HARDWARE,
        nullptr,
        flags,
        kLevels,
        static_cast<UINT>(std::size(kLevels)),
        D3D11_SDK_VERSION,
        &device_,
        &actualLevel,
        &context_);

    if (SUCCEEDED(hr) && device_ && context_) {
        videoSupport_ = true;
    } else {
        flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
        hr = D3D11CreateDevice(
            nullptr,
            D3D_DRIVER_TYPE_HARDWARE,
            nullptr,
            flags,
            kLevels,
            static_cast<UINT>(std::size(kLevels)),
            D3D11_SDK_VERSION,
            &device_,
            &actualLevel,
            &context_);
        if (FAILED(hr) || !device_ || !context_) {
            hr = D3D11CreateDevice(
                nullptr,
                D3D_DRIVER_TYPE_WARP,
                nullptr,
                flags,
                kLevels,
                static_cast<UINT>(std::size(kLevels)),
                D3D11_SDK_VERSION,
                &device_,
                &actualLevel,
                &context_);
        }
        videoSupport_ = false;
    }

    if (FAILED(hr) || !device_ || !context_) {
        device_.Reset();
        context_.Reset();
        return Status::Error(static_cast<int>(hr), "SharedD3D11Context D3D11CreateDevice failed: " + hrHex(hr));
    }

    // Enable thread-safe D3D11 immediate context access across capture/encode/decode/render threads.
    ComPtr<ID3D10Multithread> mt;
    if (SUCCEEDED(device_.As(&mt)) && mt) {
        mt->SetMultithreadProtected(TRUE);
    }

    ComPtr<IDXGIDevice> dxgiDev;
    if (SUCCEEDED(device_.As(&dxgiDev)) && dxgiDev) {
        ComPtr<IDXGIAdapter> adapter;
        if (SUCCEEDED(dxgiDev->GetAdapter(&adapter)) && adapter) {
            DXGI_ADAPTER_DESC desc{};
            if (SUCCEEDED(adapter->GetDesc(&desc))) {
                adapterLuid_ = desc.AdapterLuid;
            }
        }
    }

    return Status::Ok();
}

// ===========================================================================
// D3D11VideoProcessor
// ===========================================================================
void D3D11VideoProcessor::reset() noexcept {
    processor_.Reset();
    enumerator_.Reset();
    videoContext_.Reset();
    videoDevice_.Reset();
    boundDevice_ = nullptr;
    cachedSrcW_ = 0;
    cachedSrcH_ = 0;
    cachedDstW_ = 0;
    cachedDstH_ = 0;
}

Status D3D11VideoProcessor::ensureProcessor(ID3D11Device* device,
                                            int32_t srcW,
                                            int32_t srcH,
                                            int32_t dstW,
                                            int32_t dstH) {
    if (!device || srcW <= 0 || srcH <= 0 || dstW <= 0 || dstH <= 0) {
        return Status::Error(-1, "D3D11VideoProcessor invalid device or dimensions");
    }

    if (boundDevice_ == device && processor_ &&
        cachedSrcW_ == srcW && cachedSrcH_ == srcH &&
        cachedDstW_ == dstW && cachedDstH_ == dstH) {
        return Status::Ok();
    }

    if (boundDevice_ != device) {
        reset();
        HRESULT hr = device->QueryInterface(IID_PPV_ARGS(&videoDevice_));
        if (FAILED(hr) || !videoDevice_) {
            return Status::Error(static_cast<int>(hr),
                                 "ID3D11VideoDevice unavailable on D3D11 device: " + hrHex(hr));
        }
        ComPtr<ID3D11DeviceContext> immCtx;
        device->GetImmediateContext(&immCtx);
        if (!immCtx) {
            reset();
            return Status::Error(-1, "Failed to retrieve immediate ID3D11DeviceContext");
        }
        hr = immCtx.As(&videoContext_);
        if (FAILED(hr) || !videoContext_) {
            reset();
            return Status::Error(static_cast<int>(hr),
                                 "ID3D11VideoContext unavailable on D3D11 context: " + hrHex(hr));
        }
        boundDevice_ = device;
    }

    processor_.Reset();
    enumerator_.Reset();

    D3D11_VIDEO_PROCESSOR_CONTENT_DESC desc{};
    desc.InputFrameFormat = D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE;
    desc.InputWidth = static_cast<UINT>(srcW);
    desc.InputHeight = static_cast<UINT>(srcH);
    desc.OutputWidth = static_cast<UINT>(dstW);
    desc.OutputHeight = static_cast<UINT>(dstH);
    desc.Usage = D3D11_VIDEO_USAGE_PLAYBACK_NORMAL;

    HRESULT hr = videoDevice_->CreateVideoProcessorEnumerator(&desc, &enumerator_);
    if (FAILED(hr) || !enumerator_) {
        return Status::Error(static_cast<int>(hr),
                             "CreateVideoProcessorEnumerator failed: " + hrHex(hr));
    }

    hr = videoDevice_->CreateVideoProcessor(enumerator_.Get(), 0, &processor_);
    if (FAILED(hr) || !processor_) {
        enumerator_.Reset();
        return Status::Error(static_cast<int>(hr),
                             "CreateVideoProcessor failed: " + hrHex(hr));
    }

    // Configure clean opaque black background for AspectFit letterbox bars.
    D3D11_VIDEO_COLOR bgColor{};
    bgColor.RGBA = {0.0f, 0.0f, 0.0f, 1.0f};
    videoContext_->VideoProcessorSetOutputBackgroundColor(processor_.Get(), FALSE, &bgColor);

    cachedSrcW_ = srcW;
    cachedSrcH_ = srcH;
    cachedDstW_ = dstW;
    cachedDstH_ = dstH;
    return Status::Ok();
}

Status D3D11VideoProcessor::process(ID3D11Device* device,
                                    ID3D11DeviceContext* /*context*/,
                                    ID3D11Texture2D* srcTex,
                                    uint32_t srcSlice,
                                    int32_t srcW,
                                    int32_t srcH,
                                    ID3D11Texture2D* dstTex,
                                    int32_t dstW,
                                    int32_t dstH,
                                    const RECT* dstRect,
                                    const RECT* srcRect,
                                    Rotation rotation) {
    if (!device || !srcTex || !dstTex) {
        return Status::Error(-1, "D3D11VideoProcessor::process null device/texture");
    }

    if (auto st = ensureProcessor(device, srcW, srcH, dstW, dstH); !st) {
        return st;
    }

    D3D11_VIDEO_PROCESSOR_INPUT_VIEW_DESC inDesc{};
    inDesc.FourCC = 0;
    inDesc.ViewDimension = D3D11_VPIV_DIMENSION_TEXTURE2D;
    inDesc.Texture2D.MipSlice = 0;
    inDesc.Texture2D.ArraySlice = srcSlice;

    ComPtr<ID3D11VideoProcessorInputView> inView;
    HRESULT hr = videoDevice_->CreateVideoProcessorInputView(srcTex, enumerator_.Get(), &inDesc, &inView);
    if (FAILED(hr) || !inView) {
        return Status::Error(static_cast<int>(hr),
                             "CreateVideoProcessorInputView failed: " + hrHex(hr));
    }

    D3D11_VIDEO_PROCESSOR_OUTPUT_VIEW_DESC outDesc{};
    outDesc.ViewDimension = D3D11_VPOV_DIMENSION_TEXTURE2D;
    outDesc.Texture2D.MipSlice = 0;

    ComPtr<ID3D11VideoProcessorOutputView> outView;
    hr = videoDevice_->CreateVideoProcessorOutputView(dstTex, enumerator_.Get(), &outDesc, &outView);
    if (FAILED(hr) || !outView) {
        return Status::Error(static_cast<int>(hr),
                             "CreateVideoProcessorOutputView failed: " + hrHex(hr));
    }

    RECT sRect{0, 0, srcW, srcH};
    if (srcRect) sRect = *srcRect;
    RECT dRect{0, 0, dstW, dstH};
    if (dstRect) dRect = *dstRect;
    RECT targetRect{0, 0, dstW, dstH};

    videoContext_->VideoProcessorSetStreamFrameFormat(
        processor_.Get(), 0, D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE);
    videoContext_->VideoProcessorSetStreamSourceRect(processor_.Get(), 0, TRUE, &sRect);
    videoContext_->VideoProcessorSetStreamDestRect(processor_.Get(), 0, TRUE, &dRect);
    videoContext_->VideoProcessorSetOutputTargetRect(processor_.Get(), TRUE, &targetRect);
    videoContext_->VideoProcessorSetStreamRotation(
        processor_.Get(), 0, rotation != Rotation::None ? TRUE : FALSE, toD3D11Rotation(rotation));

    D3D11_VIDEO_PROCESSOR_STREAM stream{};
    stream.Enable = TRUE;
    stream.pInputSurface = inView.Get();

    hr = videoContext_->VideoProcessorBlt(processor_.Get(), outView.Get(), 0, 1, &stream);
    if (FAILED(hr)) {
        return Status::Error(static_cast<int>(hr), "VideoProcessorBlt failed: " + hrHex(hr));
    }
    return Status::Ok();
}

// ===========================================================================
// Helpers: GpuFrameHandle construction, cross-device open, and CPU readback
// ===========================================================================
GpuFrameHandle makeD3D11GpuHandle(ID3D11Device* dev,
                                  ID3D11Texture2D* tex,
                                  uint32_t subresourceIndex,
                                  PixelFormat nativeFormat,
                                  HANDLE sharedHandle,
                                  std::shared_ptr<void> customOwner) {
    GpuFrameHandle handle{};
    if (!tex) {
        return handle;
    }

    if (!customOwner) {
        struct ComOwner {
            ComPtr<ID3D11Device> device;
            ComPtr<ID3D11Texture2D> texture;
        };
        auto owner = std::make_shared<ComOwner>();
        owner->device = dev;
        owner->texture = tex;
        customOwner = std::move(owner);
    }

    handle.type = FrameMemoryType::D3D11Texture;
    handle.device = dev;
    handle.texture = tex;
    handle.subresourceIndex = subresourceIndex;
    handle.sharedHandle = sharedHandle;
    handle.nativeFormat = nativeFormat;
    handle.keepAlive = std::move(customOwner);
    return handle;
}

Status resolveD3D11TextureOnDevice(const GpuFrameHandle& gpu,
                                   ID3D11Device* dstDevice,
                                   ComPtr<ID3D11Texture2D>& outTex,
                                   uint32_t& outSlice) {
    outTex.Reset();
    outSlice = 0;

    if (gpu.type != FrameMemoryType::D3D11Texture || !gpu.texture || !dstDevice) {
        return Status::Error(-1, "Invalid D3D11 GpuFrameHandle or target device");
    }

    auto* srcTex = static_cast<ID3D11Texture2D*>(gpu.texture);
    if (gpu.device == dstDevice || gpu.device == nullptr) {
        outTex = srcTex;
        outSlice = gpu.subresourceIndex;
        return Status::Ok();
    }

    // Cross-device zero-copy open via shared handle
    HANDLE sh = gpu.sharedHandle;
    if (!sh) {
        ComPtr<IDXGIResource> dxgiRes;
        if (SUCCEEDED(srcTex->QueryInterface(IID_PPV_ARGS(&dxgiRes))) && dxgiRes) {
            dxgiRes->GetSharedHandle(&sh);
        }
    }
    if (!sh) {
        return Status::Error(-1, "D3D11 texture belongs to a different device and has no shared handle");
    }

    const HRESULT hr = dstDevice->OpenSharedResource(sh, IID_PPV_ARGS(&outTex));
    if (FAILED(hr) || !outTex) {
        return Status::Error(static_cast<int>(hr), "OpenSharedResource failed: " + hrHex(hr));
    }
    outSlice = 0;
    return Status::Ok();
}

Status downloadD3D11TextureToCpu(const GpuFrameHandle& gpu,
                                 int32_t width,
                                 int32_t height,
                                 PixelFormat dstFmt,
                                 RawVideoFrame& outFrame) {
    if (gpu.type != FrameMemoryType::D3D11Texture || !gpu.texture || width <= 0 || height <= 0) {
        return Status::Error(-1, "Invalid D3D11 GpuFrameHandle for CPU readback");
    }

    auto* srcTex = static_cast<ID3D11Texture2D*>(gpu.texture);
    ComPtr<ID3D11Device> dev;
    if (gpu.device) {
        dev = static_cast<ID3D11Device*>(gpu.device);
    } else {
        srcTex->GetDevice(&dev);
    }
    if (!dev) {
        return Status::Error(-1, "D3D11 texture has no associated ID3D11Device");
    }

    ComPtr<ID3D11DeviceContext> ctx;
    dev->GetImmediateContext(&ctx);
    if (!ctx) {
        return Status::Error(-1, "Failed to get ID3D11DeviceContext for CPU readback");
    }

    D3D11_TEXTURE2D_DESC srcDesc{};
    srcTex->GetDesc(&srcDesc);

    const UINT copyW = std::min<UINT>(static_cast<UINT>(width), srcDesc.Width);
    const UINT copyH = std::min<UINT>(static_cast<UINT>(height), srcDesc.Height);

    D3D11_TEXTURE2D_DESC stageDesc{};
    stageDesc.Width = copyW;
    stageDesc.Height = copyH;
    stageDesc.MipLevels = 1;
    stageDesc.ArraySize = 1;
    stageDesc.Format = srcDesc.Format;
    stageDesc.SampleDesc.Count = 1;
    stageDesc.Usage = D3D11_USAGE_STAGING;
    stageDesc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;

    ComPtr<ID3D11Texture2D> staging;
    HRESULT hr = dev->CreateTexture2D(&stageDesc, nullptr, &staging);
    if (FAILED(hr) || !staging) {
        return Status::Error(static_cast<int>(hr), "CreateTexture2D(staging) failed: " + hrHex(hr));
    }

    D3D11_BOX box{0, 0, 0, copyW, copyH, 1};
    const UINT srcSubres = D3D11CalcSubresource(0, gpu.subresourceIndex, srcDesc.MipLevels);
    ctx->CopySubresourceRegion(staging.Get(), 0, 0, 0, 0, srcTex, srcSubres, &box);

    D3D11_MAPPED_SUBRESOURCE mapped{};
    hr = ctx->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &mapped);
    if (FAILED(hr)) {
        return Status::Error(static_cast<int>(hr), "Map(staging) failed: " + hrHex(hr));
    }

    Status convSt = Status::Error(-1, "Unsupported D3D11 texture DXGI_FORMAT for CPU readback");
    if (!outFrame.allocate(dstFmt, static_cast<int32_t>(copyW), static_cast<int32_t>(copyH), 0)) {
        ctx->Unmap(staging.Get(), 0);
        return Status::Error(-1, "Failed to allocate destination CPU RawVideoFrame");
    }

    const auto* base = static_cast<const uint8_t*>(mapped.pData);
    if (srcDesc.Format == DXGI_FORMAT_B8G8R8A8_UNORM || srcDesc.Format == DXGI_FORMAT_B8G8R8X8_UNORM) {
        const auto view = RawVideoFrameView::fromPacked(
            PixelFormat::BGRA, base, static_cast<int32_t>(mapped.RowPitch),
            static_cast<int32_t>(copyW), static_cast<int32_t>(copyH), 0);
        convSt = VideoConverter::convert(view, outFrame.mutableView());
    } else if (srcDesc.Format == DXGI_FORMAT_R8G8B8A8_UNORM) {
        const auto view = RawVideoFrameView::fromPacked(
            PixelFormat::RGBA, base, static_cast<int32_t>(mapped.RowPitch),
            static_cast<int32_t>(copyW), static_cast<int32_t>(copyH), 0);
        convSt = VideoConverter::convert(view, outFrame.mutableView());
    } else if (srcDesc.Format == DXGI_FORMAT_NV12) {
        const uint8_t* uv = base + static_cast<size_t>(mapped.RowPitch) * static_cast<size_t>(copyH);
        const auto view = RawVideoFrameView::fromNV12(
            base, static_cast<int32_t>(mapped.RowPitch),
            uv, static_cast<int32_t>(mapped.RowPitch),
            static_cast<int32_t>(copyW), static_cast<int32_t>(copyH), 0);
        convSt = VideoConverter::convert(view, outFrame.mutableView());
    }

    ctx->Unmap(staging.Get(), 0);
    return convSt;
}

} // namespace fluxrtc::detail

#endif // defined(_WIN32)
