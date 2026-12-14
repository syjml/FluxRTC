//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-14
//
#if defined(_WIN32)

#include "WinCameraCapture.hpp"
#include "WinD3D11Context.hpp"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include <windows.h>
#include <d3d11.h>
#include <mfapi.h>
#include <mferror.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace fluxrtc::detail {

namespace {

using Microsoft::WRL::ComPtr;

std::string wideToUtf8(const wchar_t* wstr) {
    if (!wstr || !*wstr) return {};
    const int len = WideCharToMultiByte(CP_UTF8, 0, wstr, -1, nullptr, 0, nullptr, nullptr);
    if (len <= 1) return {};
    std::string out(static_cast<size_t>(len - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wstr, -1, out.data(), len, nullptr, nullptr);
    return out;
}

std::string hrStr(HRESULT hr) {
    char buf[32]{};
    std::snprintf(buf, sizeof(buf), "0x%08lX", static_cast<unsigned long>(hr));
    return std::string(buf);
}

void ensureMfCameraInitialized() {
    static std::once_flag once;
    std::call_once(once, []() {
        CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        MFStartup(MF_VERSION, MFSTARTUP_LITE);
    });
}

std::string getMfStringAttr(IMFActivate* act, const GUID& key) {
    wchar_t* raw = nullptr;
    UINT32 len = 0;
    if (SUCCEEDED(act->GetAllocatedString(key, &raw, &len)) && raw) {
        std::string s = wideToUtf8(raw);
        CoTaskMemFree(raw);
        return s;
    }
    return {};
}

PixelFormat fromMfSubtype(const GUID& subtype) noexcept {
    if (subtype == MFVideoFormat_NV12)  return PixelFormat::NV12;
    if (subtype == MFVideoFormat_YUY2)  return PixelFormat::YUY2;
    if (subtype == MFVideoFormat_RGB32 || subtype == MFVideoFormat_ARGB32) return PixelFormat::BGRA;
    if (subtype == MFVideoFormat_RGB24) return PixelFormat::BGR24;
    if (subtype == MFVideoFormat_I420 || subtype == MFVideoFormat_IYUV) return PixelFormat::I420;
    return PixelFormat::Unknown;
}

PixelFormat fromDxgiFormat(DXGI_FORMAT fmt) noexcept {
    switch (fmt) {
        case DXGI_FORMAT_NV12:          return PixelFormat::NV12;
        case DXGI_FORMAT_B8G8R8A8_UNORM:
        case DXGI_FORMAT_B8G8R8X8_UNORM: return PixelFormat::BGRA;
        case DXGI_FORMAT_R8G8B8A8_UNORM: return PixelFormat::RGBA;
        default:                         return PixelFormat::Unknown;
    }
}

} // namespace

std::vector<VideoDeviceInfo> enumerateWinMfCameraDevices() {
    ensureMfCameraInitialized();
    std::vector<VideoDeviceInfo> result;

    ComPtr<IMFAttributes> attrs;
    if (FAILED(MFCreateAttributes(&attrs, 1)) || !attrs) {
        return result;
    }
    attrs->SetGUID(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE, MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_GUID);

    IMFActivate** devices = nullptr;
    UINT32 count = 0;
    if (FAILED(MFEnumDeviceSources(attrs.Get(), &devices, &count)) || !devices) {
        return result;
    }

    for (UINT32 i = 0; i < count; ++i) {
        if (!devices[i]) continue;
        VideoDeviceInfo info{};
        info.id = getMfStringAttr(devices[i], MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_SYMBOLIC_LINK);
        info.name = getMfStringAttr(devices[i], MF_DEVSOURCE_ATTRIBUTE_FRIENDLY_NAME);
        if (info.id.empty()) {
            info.id = std::to_string(i);
        }
        if (info.name.empty()) {
            info.name = "Camera " + std::to_string(i);
        }
        info.sourceType = VideoSourceType::Camera;
        info.isDefault = (i == 0);
        info.screenIndex = -1;
        result.push_back(std::move(info));
        devices[i]->Release();
    }
    CoTaskMemFree(devices);
    return result;
}

struct WinMfCameraCapturer::Impl {
    VideoCaptureConfig config{};
    bool opened{false};
    bool d3dManagerBound{false};
    std::atomic<bool> zeroCopyActive{false};

    ComPtr<ID3D11Device> d3dDevice{};
    ComPtr<ID3D11DeviceContext> d3dContext{};
    ComPtr<IMFDXGIDeviceManager> dxgiManager{};
    UINT dxgiResetToken{0};

    ComPtr<IMFMediaSource> mediaSource{};
    ComPtr<IMFSourceReader> reader{};

    int32_t negotiatedW{0};
    int32_t negotiatedH{0};
    PixelFormat negotiatedFmt{PixelFormat::NV12};

    struct GpuPoolSlot {
        ComPtr<ID3D11Texture2D> tex{};
        HANDLE sharedHandle{nullptr};
    };
    std::array<GpuPoolSlot, 3> gpuPool{};
    UINT gpuPoolW{0};
    UINT gpuPoolH{0};
    DXGI_FORMAT gpuPoolFmt{DXGI_FORMAT_UNKNOWN};
    size_t gpuPoolIdx{0};

    std::atomic<bool> running{false};
    std::thread worker{};
    FrameHandler callback{};

    void stopThread() noexcept {
        running.store(false, std::memory_order_release);
        if (worker.joinable()) {
            worker.join();
        }
        callback = nullptr;
    }

    void closeAll() noexcept {
        stopThread();
        reader.Reset();
        if (mediaSource) {
            mediaSource->Shutdown();
            mediaSource.Reset();
        }
        for (auto& slot : gpuPool) {
            slot.tex.Reset();
            slot.sharedHandle = nullptr;
        }
        gpuPoolW = 0;
        gpuPoolH = 0;
        gpuPoolFmt = DXGI_FORMAT_UNKNOWN;
        dxgiManager.Reset();
        d3dContext.Reset();
        d3dDevice.Reset();
        d3dManagerBound = false;
        zeroCopyActive.store(false, std::memory_order_release);
        opened = false;
    }

    bool ensureGpuPool(UINT w, UINT h, DXGI_FORMAT fmt) {
        if (gpuPool[0].tex && gpuPoolW == w && gpuPoolH == h && gpuPoolFmt == fmt) {
            return true;
        }
        for (auto& slot : gpuPool) {
            slot.tex.Reset();
            slot.sharedHandle = nullptr;
        }
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width = w;
        desc.Height = h;
        desc.MipLevels = 1;
        desc.ArraySize = 1;
        desc.Format = fmt;
        desc.SampleDesc.Count = 1;
        desc.Usage = D3D11_USAGE_DEFAULT;
        desc.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
        desc.MiscFlags = D3D11_RESOURCE_MISC_SHARED;

        for (auto& slot : gpuPool) {
            HRESULT hr = d3dDevice->CreateTexture2D(&desc, nullptr, &slot.tex);
            if (FAILED(hr) || !slot.tex) {
                desc.MiscFlags = 0;
                hr = d3dDevice->CreateTexture2D(&desc, nullptr, &slot.tex);
                if (FAILED(hr) || !slot.tex) {
                    gpuPoolW = 0;
                    gpuPoolH = 0;
                    gpuPoolFmt = DXGI_FORMAT_UNKNOWN;
                    return false;
                }
            }
            ComPtr<IDXGIResource> dxgiRes;
            if (SUCCEEDED(slot.tex.As(&dxgiRes)) && dxgiRes) {
                dxgiRes->GetSharedHandle(&slot.sharedHandle);
            }
        }
        gpuPoolW = w;
        gpuPoolH = h;
        gpuPoolFmt = fmt;
        gpuPoolIdx = 0;
        return true;
    }

    void runLoop() {
        CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        int64_t frameIndex = 0;
        const int64_t framePeriodUs = 1'000'000LL / std::max(1, config.fps);

        while (running.load(std::memory_order_acquire)) {
            DWORD streamIdx = 0;
            DWORD flags = 0;
            LONGLONG timestampHns = 0;
            ComPtr<IMFSample> sample;

            const HRESULT hr = reader->ReadSample(
                static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM),
                0, &streamIdx, &flags, &timestampHns, &sample);
            if (FAILED(hr) || (flags & MF_SOURCE_READERF_ENDOFSTREAM)) {
                break;
            }
            if ((flags & MF_SOURCE_READERF_STREAMTICK) || !sample) {
                continue;
            }

            const int64_t ptsUs = (timestampHns > 0) ? (timestampHns / 10) : (frameIndex * framePeriodUs);

            ComPtr<IMFMediaBuffer> buf;
            if (FAILED(sample->GetBufferByIndex(0, &buf)) || !buf) {
                continue;
            }

            // 1. Prefer zero-copy D3D11 GPU surface via IMFDXGIBuffer
            ComPtr<IMFDXGIBuffer> dxgiBuf;
            if (d3dDevice && d3dContext && SUCCEEDED(buf.As(&dxgiBuf)) && dxgiBuf) {
                ComPtr<ID3D11Texture2D> srcTex;
                UINT subresource = 0;
                if (SUCCEEDED(dxgiBuf->GetResource(IID_PPV_ARGS(&srcTex))) && srcTex &&
                    SUCCEEDED(dxgiBuf->GetSubresourceIndex(&subresource))) {
                    D3D11_TEXTURE2D_DESC desc{};
                    srcTex->GetDesc(&desc);
                    const PixelFormat pfmt = fromDxgiFormat(desc.Format);
                    if (pfmt != PixelFormat::Unknown &&
                        ensureGpuPool(desc.Width, desc.Height, desc.Format)) {
                        auto& slot = gpuPool[gpuPoolIdx];
                        gpuPoolIdx = (gpuPoolIdx + 1) % gpuPool.size();
                        D3D11_BOX box{0, 0, 0, desc.Width, desc.Height, 1};
                        d3dContext->CopySubresourceRegion(
                            slot.tex.Get(), 0, 0, 0, 0, srcTex.Get(), subresource, &box);
                        auto gpuHandle = makeD3D11GpuHandle(
                            d3dDevice.Get(), slot.tex.Get(), 0, pfmt, slot.sharedHandle);
                        const auto view = RawVideoFrameView::fromGpu(
                            std::move(gpuHandle), static_cast<int32_t>(desc.Width),
                            static_cast<int32_t>(desc.Height), ptsUs);
                        zeroCopyActive.store(true, std::memory_order_release);
                        if (callback) {
                            callback(view, ptsUs);
                        }
                        ++frameIndex;
                        continue;
                    }
                }
            }

            // 2. Fallback: CPU memory buffer delivered by Media Foundation camera driver
            ComPtr<IMFMediaBuffer> contigBuf;
            if (FAILED(sample->ConvertToContiguousBuffer(&contigBuf)) || !contigBuf) {
                continue;
            }

            const int32_t w = negotiatedW;
            const int32_t h = negotiatedH;
            BYTE* ptr = nullptr;
            LONG pitch = 0;
            bool locked2d = false;
            ComPtr<IMF2DBuffer> buf2d;
            if (SUCCEEDED(contigBuf.As(&buf2d)) && buf2d && SUCCEEDED(buf2d->Lock2D(&ptr, &pitch))) {
                locked2d = true;
            } else {
                DWORD maxLen = 0;
                DWORD curLen = 0;
                if (FAILED(contigBuf->Lock(&ptr, &maxLen, &curLen))) {
                    continue;
                }
                if (negotiatedFmt == PixelFormat::NV12 || negotiatedFmt == PixelFormat::I420) {
                    pitch = w;
                } else if (negotiatedFmt == PixelFormat::YUY2) {
                    pitch = w * 2;
                } else if (negotiatedFmt == PixelFormat::BGR24) {
                    pitch = w * 3;
                } else {
                    pitch = w * 4;
                }
            }

            if (ptr && pitch > 0 && w > 0 && h > 0) {
                RawVideoFrameView view{};
                if (negotiatedFmt == PixelFormat::NV12) {
                    view = RawVideoFrameView::fromNV12(
                        ptr, pitch, ptr + static_cast<size_t>(pitch) * static_cast<size_t>(h), pitch, w, h, ptsUs);
                } else if (negotiatedFmt == PixelFormat::I420) {
                    const size_t yBytes = static_cast<size_t>(pitch) * static_cast<size_t>(h);
                    const int32_t uvPitch = (pitch + 1) / 2;
                    const size_t uvBytes = static_cast<size_t>(uvPitch) * static_cast<size_t>((h + 1) / 2);
                    view = RawVideoFrameView::fromI420(
                        ptr, pitch, ptr + yBytes, uvPitch, ptr + yBytes + uvBytes, uvPitch, w, h, ptsUs);
                } else if (negotiatedFmt != PixelFormat::Unknown) {
                    view = RawVideoFrameView::fromPacked(negotiatedFmt, ptr, pitch, w, h, ptsUs);
                }

                if (view.isValid() && callback) {
                    callback(view, ptsUs);
                }
                ++frameIndex;
            }

            if (locked2d) {
                buf2d->Unlock2D();
            } else {
                contigBuf->Unlock();
            }
        }
        CoUninitialize();
    }
};

WinMfCameraCapturer::WinMfCameraCapturer() : impl_(std::make_unique<Impl>()) {}
WinMfCameraCapturer::~WinMfCameraCapturer() { close(); }

Status WinMfCameraCapturer::open(const VideoCaptureConfig& config) {
    close();
    ensureMfCameraInitialized();

    ComPtr<IMFAttributes> enumAttrs;
    HRESULT hr = MFCreateAttributes(&enumAttrs, 1);
    if (FAILED(hr) || !enumAttrs) {
        return Status::Error(static_cast<int>(hr), "MFCreateAttributes(camera) failed");
    }
    enumAttrs->SetGUID(MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE, MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_GUID);

    IMFActivate** devices = nullptr;
    UINT32 count = 0;
    hr = MFEnumDeviceSources(enumAttrs.Get(), &devices, &count);
    if (FAILED(hr) || count == 0 || !devices) {
        if (devices) CoTaskMemFree(devices);
        return Status::Error(-1, "No Media Foundation video capture camera found");
    }

    // Match requested deviceId (empty -> default 0, numeric index, symbolic link, or friendly name)
    UINT32 selectedIdx = UINT32_MAX;
    if (config.deviceId.empty() || config.deviceId == "default") {
        selectedIdx = 0;
    } else {
        if (std::all_of(config.deviceId.begin(), config.deviceId.end(),
                        [](unsigned char c) { return c >= '0' && c <= '9'; })) {
            const UINT32 idx = static_cast<UINT32>(std::stoul(config.deviceId));
            if (idx < count) selectedIdx = idx;
        }
        if (selectedIdx == UINT32_MAX) {
            for (UINT32 i = 0; i < count; ++i) {
                if (!devices[i]) continue;
                const std::string sym = getMfStringAttr(devices[i], MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_SYMBOLIC_LINK);
                const std::string name = getMfStringAttr(devices[i], MF_DEVSOURCE_ATTRIBUTE_FRIENDLY_NAME);
                if (config.deviceId == sym || config.deviceId == name) {
                    selectedIdx = i;
                    break;
                }
            }
        }
    }

    ComPtr<IMFActivate> chosen;
    if (selectedIdx < count && devices[selectedIdx]) {
        chosen = devices[selectedIdx];
    }
    for (UINT32 i = 0; i < count; ++i) {
        if (devices[i]) devices[i]->Release();
    }
    CoTaskMemFree(devices);

    if (!chosen) {
        return Status::Error(-1, "Requested Media Foundation camera not found: " + config.deviceId);
    }

    hr = chosen->ActivateObject(IID_PPV_ARGS(&impl_->mediaSource));
    if (FAILED(hr) || !impl_->mediaSource) {
        close();
        return Status::Error(static_cast<int>(hr), "MF ActivateObject(camera) failed: " + hrStr(hr));
    }

    // Bind SharedD3D11Context to IMFSourceReader for hardware DXGI zero-copy frames when supported
    ComPtr<IMFAttributes> readerAttrs;
    hr = MFCreateAttributes(&readerAttrs, 3);
    if (SUCCEEDED(hr) && readerAttrs) {
        readerAttrs->SetUINT32(MF_SOURCE_READER_ENABLE_ADVANCED_VIDEO_PROCESSING, TRUE);
        auto& sharedD3D = SharedD3D11Context::instance();
        if (sharedD3D.ensure().ok() && sharedD3D.device()) {
            impl_->d3dDevice = sharedD3D.device();
            impl_->d3dContext = sharedD3D.context();
            if (SUCCEEDED(MFCreateDXGIDeviceManager(&impl_->dxgiResetToken, &impl_->dxgiManager)) &&
                impl_->dxgiManager &&
                SUCCEEDED(impl_->dxgiManager->ResetDevice(impl_->d3dDevice.Get(), impl_->dxgiResetToken))) {
                readerAttrs->SetUnknown(MF_SOURCE_READER_D3D_MANAGER, impl_->dxgiManager.Get());
                impl_->d3dManagerBound = true;
            }
        }
    }

    hr = MFCreateSourceReaderFromMediaSource(impl_->mediaSource.Get(), readerAttrs.Get(), &impl_->reader);
    if (FAILED(hr) || !impl_->reader) {
        // Retry without D3D manager for drivers that reject DXGI surfaces
        impl_->d3dManagerBound = false;
        impl_->dxgiManager.Reset();
        hr = MFCreateSourceReaderFromMediaSource(impl_->mediaSource.Get(), nullptr, &impl_->reader);
        if (FAILED(hr) || !impl_->reader) {
            close();
            return Status::Error(static_cast<int>(hr), "MFCreateSourceReaderFromMediaSource failed: " + hrStr(hr));
        }
    }

    // Request NV12 (hardware zero-copy preferred), falling back to RGB32 / YUY2 / native type
    const GUID preferredSubtypes[] = {MFVideoFormat_NV12, MFVideoFormat_RGB32, MFVideoFormat_YUY2};
    bool configured = false;
    for (const GUID& subtype : preferredSubtypes) {
        ComPtr<IMFMediaType> desired;
        if (FAILED(MFCreateMediaType(&desired)) || !desired) continue;
        desired->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
        desired->SetGUID(MF_MT_SUBTYPE, subtype);
        MFSetAttributeSize(desired.Get(), MF_MT_FRAME_SIZE,
                           static_cast<UINT32>(config.width), static_cast<UINT32>(config.height));
        MFSetAttributeRatio(desired.Get(), MF_MT_FRAME_RATE, static_cast<UINT32>(config.fps), 1);
        if (SUCCEEDED(impl_->reader->SetCurrentMediaType(
                static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM), nullptr, desired.Get()))) {
            configured = true;
            break;
        }
        // Retry subtype only (let camera pick its native resolution/fps)
        ComPtr<IMFMediaType> subtypeOnly;
        if (SUCCEEDED(MFCreateMediaType(&subtypeOnly)) && subtypeOnly) {
            subtypeOnly->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
            subtypeOnly->SetGUID(MF_MT_SUBTYPE, subtype);
            if (SUCCEEDED(impl_->reader->SetCurrentMediaType(
                    static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM), nullptr, subtypeOnly.Get()))) {
                configured = true;
                break;
            }
        }
    }
    (void)configured;

    ComPtr<IMFMediaType> actual;
    hr = impl_->reader->GetCurrentMediaType(static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM), &actual);
    if (FAILED(hr) || !actual) {
        close();
        return Status::Error(static_cast<int>(hr), "MF camera GetCurrentMediaType failed");
    }

    UINT32 w = 0;
    UINT32 h = 0;
    MFGetAttributeSize(actual.Get(), MF_MT_FRAME_SIZE, &w, &h);
    GUID subtype{};
    actual->GetGUID(MF_MT_SUBTYPE, &subtype);
    const PixelFormat actualFmt = fromMfSubtype(subtype);
    if (w == 0 || h == 0 || actualFmt == PixelFormat::Unknown) {
        close();
        return Status::Error(-1, "MF camera negotiated unsupported video format or zero dimensions");
    }

    impl_->config = config;
    impl_->negotiatedW = static_cast<int32_t>(w);
    impl_->negotiatedH = static_cast<int32_t>(h);
    impl_->negotiatedFmt = actualFmt;
    impl_->opened = true;
    return Status::Ok();
}

Status WinMfCameraCapturer::start(FrameHandler onFrame) {
    if (!isOpen()) {
        return Status::Error(-1, "WinMfCameraCapturer is not open");
    }
    if (!onFrame) {
        return Status::Error(-1, "WinMfCameraCapturer requires a non-empty callback");
    }
    if (impl_->running.load(std::memory_order_acquire)) {
        return Status::Ok();
    }
    impl_->callback = std::move(onFrame);
    impl_->running.store(true, std::memory_order_release);
    impl_->worker = std::thread([this]() { impl_->runLoop(); });
    return Status::Ok();
}

void WinMfCameraCapturer::stop() noexcept {
    if (impl_) impl_->stopThread();
}

void WinMfCameraCapturer::close() noexcept {
    if (impl_) impl_->closeAll();
}

bool WinMfCameraCapturer::isOpen() const noexcept {
    return impl_ && impl_->opened;
}

std::string_view WinMfCameraCapturer::backendName() const noexcept {
    if (!impl_ || !impl_->opened) return {};
    return (impl_->zeroCopyActive.load(std::memory_order_acquire) || impl_->d3dManagerBound)
               ? "mf_d3d11"
               : "mf";
}

} // namespace fluxrtc::detail

#endif // defined(_WIN32)
