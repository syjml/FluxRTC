//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-14
//
#pragma once

#if defined(_WIN32)

#include <fluxrtc/types.hpp>
#include <fluxrtc/video_frame.hpp>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include <windows.h>
#include <d3d11.h>
#include <dxgi1_2.h>
#include <wrl/client.h>

#include <cstdint>
#include <memory>
#include <mutex>

namespace fluxrtc::detail {

/// Process-wide multithread-protected D3D11 device shared across WGC/DXGI capture,
/// Media Foundation zero-copy encoder, FFmpeg D3D11VA zero-copy decoder, and D3D11/OpenGL renderers.
class SharedD3D11Context {
public:
    static SharedD3D11Context& instance();

    /// Ensures the shared D3D11 device/context is initialized.
    [[nodiscard]] Status ensure();

    [[nodiscard]] ID3D11Device* device() const noexcept { return device_.Get(); }
    [[nodiscard]] ID3D11DeviceContext* context() const noexcept { return context_.Get(); }
    [[nodiscard]] LUID adapterLuid() const noexcept { return adapterLuid_; }
    [[nodiscard]] bool hasVideoSupport() const noexcept { return videoSupport_; }

private:
    SharedD3D11Context() = default;

    std::mutex mutex_{};
    Microsoft::WRL::ComPtr<ID3D11Device> device_{};
    Microsoft::WRL::ComPtr<ID3D11DeviceContext> context_{};
    LUID adapterLuid_{};
    bool videoSupport_{false};
};

/// Hardware GPU color conversion (BGRA <-> NV12), scaling, rotation, and viewport blitting
/// via ID3D11VideoProcessor (zero CPU copy, zero shader compilation dependency).
class D3D11VideoProcessor {
public:
    D3D11VideoProcessor() = default;
    ~D3D11VideoProcessor() { reset(); }

    D3D11VideoProcessor(const D3D11VideoProcessor&) = delete;
    D3D11VideoProcessor& operator=(const D3D11VideoProcessor&) = delete;

    void reset() noexcept;

    /// Converts/scales/rotates `srcTex[srcSlice]` into `dstTex` entirely in GPU VRAM.
    /// `dstRect` (optional) specifies the target rectangle inside `dstTex` for AspectFit/AspectFill;
    /// areas outside `dstRect` are filled with opaque black.
    [[nodiscard]] Status process(ID3D11Device* device,
                                 ID3D11DeviceContext* context,
                                 ID3D11Texture2D* srcTex,
                                 uint32_t srcSlice,
                                 int32_t srcW,
                                 int32_t srcH,
                                 ID3D11Texture2D* dstTex,
                                 int32_t dstW,
                                 int32_t dstH,
                                 const RECT* dstRect = nullptr,
                                 const RECT* srcRect = nullptr,
                                 Rotation rotation = Rotation::None);

private:
    [[nodiscard]] Status ensureProcessor(ID3D11Device* device,
                                         int32_t srcW,
                                         int32_t srcH,
                                         int32_t dstW,
                                         int32_t dstH);

    ID3D11Device* boundDevice_{nullptr};
    Microsoft::WRL::ComPtr<ID3D11VideoDevice> videoDevice_{};
    Microsoft::WRL::ComPtr<ID3D11VideoContext> videoContext_{};
    Microsoft::WRL::ComPtr<ID3D11VideoProcessorEnumerator> enumerator_{};
    Microsoft::WRL::ComPtr<ID3D11VideoProcessor> processor_{};
    int32_t cachedSrcW_{0};
    int32_t cachedSrcH_{0};
    int32_t cachedDstW_{0};
    int32_t cachedDstH_{0};
};

/// Wraps a D3D11 texture into a reference-counted GpuFrameHandle.
/// If `customOwner` is null, adds a COM reference on `tex` (and `dev`) released when keepAlive expires.
[[nodiscard]] GpuFrameHandle makeD3D11GpuHandle(ID3D11Device* dev,
                                                ID3D11Texture2D* tex,
                                                uint32_t subresourceIndex,
                                                PixelFormat nativeFormat,
                                                HANDLE sharedHandle = nullptr,
                                                std::shared_ptr<void> customOwner = nullptr);

/// Opens a texture on `dstDevice` if `gpu.device != dstDevice` and `gpu.sharedHandle != nullptr`.
/// If already on `dstDevice`, simply AddRefs and returns `gpu.texture`.
[[nodiscard]] Status resolveD3D11TextureOnDevice(const GpuFrameHandle& gpu,
                                                 ID3D11Device* dstDevice,
                                                 Microsoft::WRL::ComPtr<ID3D11Texture2D>& outTex,
                                                 uint32_t& outSlice);

/// Downloads a D3D11 GPU texture (BGRA or NV12) into a CPU RawVideoFrame of format `dstFmt`.
/// Used transparently when a downstream consumer (e.g. software encoder) requires CPU pixels.
[[nodiscard]] Status downloadD3D11TextureToCpu(const GpuFrameHandle& gpu,
                                               int32_t width,
                                               int32_t height,
                                               PixelFormat dstFmt,
                                               RawVideoFrame& outFrame);

} // namespace fluxrtc::detail

#endif // defined(_WIN32)
