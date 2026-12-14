//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-14
//
#if defined(_WIN32)

#include "WinScreenCapture.hpp"
#include "WinD3D11Context.hpp"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include <windows.h>
#include <d3d11.h>
#include <dxgi1_2.h>
#include <inspectable.h>
#include <objidl.h>
#include <roapi.h>
#include <winstring.h>
#include <wrl/client.h>

#include <windows.foundation.h>
#include <windows.graphics.capture.h>
#include <windows.graphics.capture.interop.h>
#include <windows.graphics.directx.direct3d11.interop.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace fluxrtc::detail {

namespace {

using Microsoft::WRL::ComPtr;

// ---------------------------------------------------------------------------
// Helpers: string conversion, HRESULT formatting, monitor & target resolution
// ---------------------------------------------------------------------------
std::string wideToUtf8(const wchar_t* wstr) {
    if (!wstr || !*wstr) return {};
    const int len = WideCharToMultiByte(CP_UTF8, 0, wstr, -1, nullptr, 0, nullptr, nullptr);
    if (len <= 1) return {};
    std::string out(static_cast<size_t>(len - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wstr, -1, out.data(), len, nullptr, nullptr);
    return out;
}

std::string hrToString(HRESULT hr) {
    char buf[32]{};
    std::snprintf(buf, sizeof(buf), "0x%08lX", static_cast<unsigned long>(hr));
    return std::string(buf);
}

struct MonitorEntry {
    HMONITOR handle{nullptr};
    RECT rect{};
    int32_t physWidth{0};
    int32_t physHeight{0};
    bool isPrimary{false};
    std::wstring deviceName{};
};

std::vector<MonitorEntry> collectMonitors() {
    std::vector<MonitorEntry> monitors;
    auto enumProc = [](HMONITOR hMon, HDC, LPRECT, LPARAM lParam) -> BOOL {
        auto* list = reinterpret_cast<std::vector<MonitorEntry>*>(lParam);
        MONITORINFOEXW mi{};
        mi.cbSize = sizeof(mi);
        if (!GetMonitorInfoW(hMon, &mi)) {
            return TRUE;
        }
        MonitorEntry entry{};
        entry.handle = hMon;
        entry.rect = mi.rcMonitor;
        entry.isPrimary = (mi.dwFlags & MONITORINFOF_PRIMARY) != 0;
        entry.deviceName = mi.szDevice;

        DEVMODEW dm{};
        dm.dmSize = sizeof(dm);
        if (EnumDisplaySettingsW(mi.szDevice, ENUM_CURRENT_SETTINGS, &dm) &&
            dm.dmPelsWidth > 0 && dm.dmPelsHeight > 0) {
            entry.physWidth = static_cast<int32_t>(dm.dmPelsWidth);
            entry.physHeight = static_cast<int32_t>(dm.dmPelsHeight);
        } else {
            entry.physWidth = static_cast<int32_t>(mi.rcMonitor.right - mi.rcMonitor.left);
            entry.physHeight = static_cast<int32_t>(mi.rcMonitor.bottom - mi.rcMonitor.top);
        }
        list->push_back(std::move(entry));
        return TRUE;
    };

    EnumDisplayMonitors(nullptr, nullptr, enumProc, reinterpret_cast<LPARAM>(&monitors));

    // Keep primary monitor at index 0 for predictable "screen:0" / default behavior.
    std::stable_sort(monitors.begin(), monitors.end(), [](const MonitorEntry& a, const MonitorEntry& b) {
        return a.isPrimary && !b.isPrimary;
    });
    return monitors;
}

struct CaptureTarget {
    bool isWindow{false};
    HWND hwnd{nullptr};
    MonitorEntry monitor{};
};

Status resolveCaptureTarget(const VideoCaptureConfig& cfg, CaptureTarget& outTarget) {
    // 1. Native window handle (WGC / GDI)
    if (cfg.windowHandle != 0) {
        HWND hw = reinterpret_cast<HWND>(cfg.windowHandle);
        if (!IsWindow(hw)) {
            return Status::Error(-1, "Invalid or non-existent window handle (HWND)");
        }
        outTarget = CaptureTarget{};
        outTarget.isWindow = true;
        outTarget.hwnd = hw;
        return Status::Ok();
    }

    const auto monitors = collectMonitors();
    if (monitors.empty()) {
        return Status::Error(-1, "No active Windows display monitors detected");
    }

    // 2. Zero-based display screen index (defaults to 0 = primary monitor)
    if (cfg.screenIndex < 0) {
        return Status::Error(-1, "Screen index must be non-negative");
    }
    const size_t idx = static_cast<size_t>(cfg.screenIndex);
    if (idx >= monitors.size()) {
        return Status::Error(-1, "Screen index " + std::to_string(cfg.screenIndex) +
                                     " out of range (detected " + std::to_string(monitors.size()) + ")");
    }
    outTarget = CaptureTarget{};
    outTarget.monitor = monitors[idx];
    return Status::Ok();
}

// ---------------------------------------------------------------------------
// Dynamic WinRT / D3D11 loader (zero hard link dependency on Win10-only DLLs)
// ---------------------------------------------------------------------------
struct WinRtApi {
    HMODULE combase{nullptr};
    HMODULE d3d11{nullptr};

    decltype(&::RoInitialize) roInitialize{nullptr};
    decltype(&::RoUninitialize) roUninitialize{nullptr};
    decltype(&::RoGetActivationFactory) roGetActivationFactory{nullptr};
    decltype(&::WindowsCreateStringReference) createStringRef{nullptr};

    decltype(&::D3D11CreateDevice) d3d11CreateDevice{nullptr};
    using CreateD3D11DeviceFromDxgiFn = HRESULT(STDAPICALLTYPE*)(IDXGIDevice*, IInspectable**);
    CreateD3D11DeviceFromDxgiFn createD3D11DeviceFromDxgi{nullptr};

    bool loaded{false};

    static const WinRtApi& instance() {
        static WinRtApi api;
        static std::once_flag once;
        std::call_once(once, []() {
            api.combase = LoadLibraryW(L"combase.dll");
            api.d3d11 = LoadLibraryW(L"d3d11.dll");
            if (api.combase) {
                api.roInitialize = reinterpret_cast<decltype(&::RoInitialize)>(
                    GetProcAddress(api.combase, "RoInitialize"));
                api.roUninitialize = reinterpret_cast<decltype(&::RoUninitialize)>(
                    GetProcAddress(api.combase, "RoUninitialize"));
                api.roGetActivationFactory = reinterpret_cast<decltype(&::RoGetActivationFactory)>(
                    GetProcAddress(api.combase, "RoGetActivationFactory"));
                api.createStringRef = reinterpret_cast<decltype(&::WindowsCreateStringReference)>(
                    GetProcAddress(api.combase, "WindowsCreateStringReference"));
            }
            if (api.d3d11) {
                api.d3d11CreateDevice = reinterpret_cast<decltype(&::D3D11CreateDevice)>(
                    GetProcAddress(api.d3d11, "D3D11CreateDevice"));
                api.createD3D11DeviceFromDxgi = reinterpret_cast<CreateD3D11DeviceFromDxgiFn>(
                    GetProcAddress(api.d3d11, "CreateDirect3D11DeviceFromDXGIDevice"));
            }
            api.loaded = api.roInitialize && api.roUninitialize && api.roGetActivationFactory &&
                         api.createStringRef && api.d3d11CreateDevice && api.createD3D11DeviceFromDxgi;
        });
        return api;
    }
};

struct ScopedRoInit {
    bool initialized{false};
    explicit ScopedRoInit(const WinRtApi& api) {
        if (api.roInitialize) {
            const HRESULT hr = api.roInitialize(RO_INIT_MULTITHREADED);
            if (SUCCEEDED(hr)) {
                initialized = true;
            }
        }
    }
    ~ScopedRoInit() {
        if (initialized) {
            const auto& api = WinRtApi::instance();
            if (api.roUninitialize) {
                api.roUninitialize();
            }
        }
    }
    ScopedRoInit(const ScopedRoInit&) = delete;
    ScopedRoInit& operator=(const ScopedRoInit&) = delete;
};

// Windows 11 24H2 IGraphicsCaptureSession5 (optional runtime QI to lift the 60 fps DWM cap)
struct __declspec(uuid("67C0EA62-1F85-5061-925A-239BE0AC09CB"))
FluxIGraphicsCaptureSession5 : public IInspectable {
    virtual HRESULT STDMETHODCALLTYPE get_MinUpdateInterval(ABI::Windows::Foundation::TimeSpan* value) = 0;
    virtual HRESULT STDMETHODCALLTYPE put_MinUpdateInterval(ABI::Windows::Foundation::TimeSpan value) = 0;
};

// Minimal agile WinRT TypedEventHandler for Direct3D11CaptureFramePool::FrameArrived
using WgcFrameArrivedBase =
    __FITypedEventHandler_2_Windows__CGraphics__CCapture__CDirect3D11CaptureFramePool_IInspectable;

class WgcFrameArrivedHandler final : public WgcFrameArrivedBase {
public:
    using Callback = std::function<void(ABI::Windows::Graphics::Capture::IDirect3D11CaptureFramePool*)>;

    explicit WgcFrameArrivedHandler(Callback cb) : callback_(std::move(cb)) {}

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppvObject) override {
        if (!ppvObject) return E_POINTER;
        if (riid == __uuidof(IUnknown) ||
            riid == __uuidof(WgcFrameArrivedBase) ||
            riid == __uuidof(IAgileObject)) {
            *ppvObject = static_cast<WgcFrameArrivedBase*>(this);
            AddRef();
            return S_OK;
        }
        *ppvObject = nullptr;
        return E_NOINTERFACE;
    }

    ULONG STDMETHODCALLTYPE AddRef() override {
        return refCount_.fetch_add(1, std::memory_order_relaxed) + 1;
    }

    ULONG STDMETHODCALLTYPE Release() override {
        const ULONG n = refCount_.fetch_sub(1, std::memory_order_acq_rel) - 1;
        if (n == 0) {
            delete this;
        }
        return n;
    }

    HRESULT STDMETHODCALLTYPE Invoke(
        ABI::Windows::Graphics::Capture::IDirect3D11CaptureFramePool* sender,
        IInspectable*) override {
        if (callback_) {
            callback_(sender);
        }
        return S_OK;
    }

private:
    std::atomic<ULONG> refCount_{1};
    Callback callback_{};
};

// ===========================================================================
// Backend 1: Windows Graphics Capture (WGC)
// ===========================================================================
class WinWgcScreenCapturer final : public WinScreenCapturer {
public:
    ~WinWgcScreenCapturer() override { close(); }

    std::string_view backendName() const noexcept override { return "wgc"; }

    Status open(const VideoCaptureConfig& config) override {
        close();

        const auto& api = WinRtApi::instance();
        if (!api.loaded) {
            return Status::Error(-1, "WGC requires Windows 10 1903+ WinRT/D3D11 runtime APIs");
        }

        CaptureTarget target{};
        if (auto st = resolveCaptureTarget(config, target); !st) {
            return st;
        }

        roInit_ = std::make_unique<ScopedRoInit>(api);

        // 1. Reuse shared multithread-protected D3D11 device so WGC frames stay zero-copy
        // with Media Foundation encoder and D3D11/OpenGL renderers.
        auto& sharedD3D = SharedD3D11Context::instance();
        if (auto st = sharedD3D.ensure(); st.ok()) {
            d3dDevice_ = sharedD3D.device();
            d3dContext_ = sharedD3D.context();
        } else {
            static constexpr D3D_FEATURE_LEVEL kLevels[] = {
                D3D_FEATURE_LEVEL_11_1,
                D3D_FEATURE_LEVEL_11_0,
                D3D_FEATURE_LEVEL_10_1,
                D3D_FEATURE_LEVEL_10_0,
            };
            D3D_FEATURE_LEVEL actualLevel{};
            HRESULT hr = api.d3d11CreateDevice(
                nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                kLevels, static_cast<UINT>(std::size(kLevels)), D3D11_SDK_VERSION,
                &d3dDevice_, &actualLevel, &d3dContext_);
            if (FAILED(hr) || !d3dDevice_ || !d3dContext_) {
                close();
                return Status::Error(static_cast<int>(hr), "WGC D3D11CreateDevice failed: " + hrToString(hr));
            }
        }

        ComPtr<IDXGIDevice> dxgiDevice;
        HRESULT hr = d3dDevice_.As(&dxgiDevice);
        if (FAILED(hr)) {
            close();
            return Status::Error(static_cast<int>(hr), "WGC QueryInterface(IDXGIDevice) failed: " + hrToString(hr));
        }

        ComPtr<IInspectable> inspectableDevice;
        hr = api.createD3D11DeviceFromDxgi(dxgiDevice.Get(), &inspectableDevice);
        if (FAILED(hr) || !inspectableDevice) {
            close();
            return Status::Error(static_cast<int>(hr),
                                 "WGC CreateDirect3D11DeviceFromDXGIDevice failed: " + hrToString(hr));
        }

        hr = inspectableDevice.As(&winrtDevice_);
        if (FAILED(hr) || !winrtDevice_) {
            close();
            return Status::Error(static_cast<int>(hr), "WGC QueryInterface(IDirect3DDevice) failed: " + hrToString(hr));
        }

        // 2. Create GraphicsCaptureItem for monitor or window via IGraphicsCaptureItemInterop
        const wchar_t* kItemClass = RuntimeClass_Windows_Graphics_Capture_GraphicsCaptureItem;
        HSTRING_HEADER itemHeader{};
        HSTRING itemClassHstr = nullptr;
        hr = api.createStringRef(kItemClass, static_cast<UINT32>(wcslen(kItemClass)), &itemHeader, &itemClassHstr);
        if (FAILED(hr)) {
            close();
            return Status::Error(static_cast<int>(hr), "WGC WindowsCreateStringReference(Item) failed");
        }

        ComPtr<IGraphicsCaptureItemInterop> itemInterop;
        hr = api.roGetActivationFactory(itemClassHstr, IID_PPV_ARGS(&itemInterop));
        if (FAILED(hr) || !itemInterop) {
            close();
            return Status::Error(static_cast<int>(hr),
                                 "WGC GraphicsCaptureItem factory unavailable (requires Windows 10 1903+): " +
                                     hrToString(hr));
        }

        if (target.isWindow) {
            hr = itemInterop->CreateForWindow(target.hwnd, IID_PPV_ARGS(&captureItem_));
        } else {
            hr = itemInterop->CreateForMonitor(target.monitor.handle, IID_PPV_ARGS(&captureItem_));
        }
        if (FAILED(hr) || !captureItem_) {
            close();
            return Status::Error(static_cast<int>(hr),
                                 "WGC CreateForMonitor/CreateForWindow failed: " + hrToString(hr));
        }

        hr = captureItem_->get_Size(&poolSize_);
        if (FAILED(hr) || poolSize_.Width <= 0 || poolSize_.Height <= 0) {
            close();
            return Status::Error(static_cast<int>(hr), "WGC capture item returned invalid size");
        }

        // 3. Verify Direct3D11CaptureFramePoolStatics2 (CreateFreeThreaded) availability
        const wchar_t* kPoolClass = RuntimeClass_Windows_Graphics_Capture_Direct3D11CaptureFramePool;
        HSTRING_HEADER poolHeader{};
        HSTRING poolClassHstr = nullptr;
        hr = api.createStringRef(kPoolClass, static_cast<UINT32>(wcslen(kPoolClass)), &poolHeader, &poolClassHstr);
        if (FAILED(hr)) {
            close();
            return Status::Error(static_cast<int>(hr), "WGC WindowsCreateStringReference(FramePool) failed");
        }

        hr = api.roGetActivationFactory(poolClassHstr, IID_PPV_ARGS(&framePoolStatics_));
        if (FAILED(hr) || !framePoolStatics_) {
            close();
            return Status::Error(static_cast<int>(hr),
                                 "WGC Direct3D11CaptureFramePoolStatics2 (CreateFreeThreaded) unavailable: " +
                                     hrToString(hr));
        }

        config_ = config;
        target_ = target;

        // Create initial frame pool & session now so open() surfaces permission/creation failures immediately.
        if (auto st = createSessionLocked(); !st) {
            close();
            return st;
        }

        opened_ = true;
        return Status::Ok();
    }

    Status start(FrameHandler onFrame) override {
        if (!opened_) {
            return Status::Error(-1, "WGC capturer is not open");
        }
        if (!onFrame) {
            return Status::Error(-1, "WGC capturer requires a frame callback");
        }
        if (running_.load(std::memory_order_acquire)) {
            return Status::Ok();
        }

        {
            std::lock_guard<std::mutex> lock(stateMutex_);
            if (!framePool_ || !session_) {
                if (auto st = createSessionLocked(); !st) {
                    return st;
                }
            }

            latestFrame_.reset();
            spareFrame_.reset();
            latestGpuFrame_ = {};

            handler_.Attach(new WgcFrameArrivedHandler(
                [this](ABI::Windows::Graphics::Capture::IDirect3D11CaptureFramePool* sender) {
                    onFrameArrived(sender);
                }));
            const HRESULT regHr = framePool_->add_FrameArrived(handler_.Get(), &frameArrivedToken_);
            if (FAILED(regHr)) {
                handler_.Reset();
                return Status::Error(static_cast<int>(regHr), "WGC add_FrameArrived failed: " + hrToString(regHr));
            }
            tokenRegistered_ = true;

            const HRESULT startHr = session_->StartCapture();
            if (FAILED(startHr)) {
                framePool_->remove_FrameArrived(frameArrivedToken_);
                tokenRegistered_ = false;
                handler_.Reset();
                return Status::Error(static_cast<int>(startHr), "WGC StartCapture failed: " + hrToString(startHr));
            }
        }

        callback_ = std::move(onFrame);
        running_.store(true, std::memory_order_release);
        worker_ = std::thread([this]() { runEmitLoop(); });
        return Status::Ok();
    }

    void stop() noexcept override {
        running_.store(false, std::memory_order_release);
        frameCv_.notify_all();
        if (worker_.joinable()) {
            worker_.join();
        }

        // Unregister callback & close active session/pool safely so no callbacks fire after stop().
        ComPtr<ABI::Windows::Graphics::Capture::IDirect3D11CaptureFramePool> poolToClose;
        ComPtr<ABI::Windows::Graphics::Capture::IGraphicsCaptureSession> sessionToClose;
        EventRegistrationToken tok{};
        bool hadToken = false;
        {
            std::lock_guard<std::mutex> lock(stateMutex_);
            hadToken = tokenRegistered_;
            tok = frameArrivedToken_;
            tokenRegistered_ = false;
            poolToClose = std::move(framePool_);
            sessionToClose = std::move(session_);
            handler_.Reset();
        }

        if (poolToClose && hadToken) {
            poolToClose->remove_FrameArrived(tok);
        }
        if (sessionToClose) {
            ComPtr<ABI::Windows::Foundation::IClosable> closable;
            if (SUCCEEDED(sessionToClose.As(&closable)) && closable) {
                closable->Close();
            }
        }
        if (poolToClose) {
            ComPtr<ABI::Windows::Foundation::IClosable> closable;
            if (SUCCEEDED(poolToClose.As(&closable)) && closable) {
                closable->Close();
            }
        }

        callback_ = nullptr;
    }

    void close() noexcept override {
        stop();
        {
            std::lock_guard<std::mutex> lock(stateMutex_);
            stagingTex_.Reset();
            stagingW_ = 0;
            stagingH_ = 0;
            for (auto& slot : gpuPool_) {
                slot.tex.Reset();
                slot.sharedHandle = nullptr;
            }
            gpuPoolW_ = 0;
            gpuPoolH_ = 0;
            latestGpuFrame_ = {};
            captureItem_.Reset();
            framePoolStatics_.Reset();
            winrtDevice_.Reset();
            d3dContext_.Reset();
            d3dDevice_.Reset();
            latestFrame_.reset();
            spareFrame_.reset();
            latestGpuFrame_ = {};
            opened_ = false;
        }
        roInit_.reset();
    }

private:
    Status createSessionLocked() {
        HRESULT hr = captureItem_->get_Size(&poolSize_);
        if (FAILED(hr) || poolSize_.Width <= 0 || poolSize_.Height <= 0) {
            return Status::Error(static_cast<int>(hr), "WGC get_Size failed: " + hrToString(hr));
        }

        hr = framePoolStatics_->CreateFreeThreaded(
            winrtDevice_.Get(),
            ABI::Windows::Graphics::DirectX::DirectXPixelFormat_B8G8R8A8UIntNormalized,
            2,
            poolSize_,
            &framePool_);
        if (FAILED(hr) || !framePool_) {
            return Status::Error(static_cast<int>(hr),
                                 "WGC CreateFreeThreaded frame pool failed: " + hrToString(hr));
        }

        hr = framePool_->CreateCaptureSession(captureItem_.Get(), &session_);
        if (FAILED(hr) || !session_) {
            framePool_.Reset();
            return Status::Error(static_cast<int>(hr),
                                 "WGC CreateCaptureSession failed: " + hrToString(hr));
        }

        // Cursor toggle (Windows 10 2004+)
        ComPtr<ABI::Windows::Graphics::Capture::IGraphicsCaptureSession2> session2;
        if (SUCCEEDED(session_.As(&session2)) && session2) {
            session2->put_IsCursorCaptureEnabled(config_.captureCursor ? TRUE : FALSE);
        }

        // Yellow capture border toggle (Windows 11 Build 20348+)
        if (config_.hideCaptureBorder) {
            ComPtr<ABI::Windows::Graphics::Capture::IGraphicsCaptureSession3> session3;
            if (SUCCEEDED(session_.As(&session3)) && session3) {
                // Best-effort: silently ignored if OS policy/Win10 forbids hiding the border.
                session3->put_IsBorderRequired(FALSE);
            }
        }

        // Lift Windows 11 24H2 default 60 fps DWM throttle when higher fps is requested
        ComPtr<FluxIGraphicsCaptureSession5> session5;
        if (SUCCEEDED(session_.As(&session5)) && session5) {
            ABI::Windows::Foundation::TimeSpan minInterval{};
            minInterval.Duration = 0; // Deliver updates immediately; pacing is handled in runEmitLoop
            session5->put_MinUpdateInterval(minInterval);
        }

        return Status::Ok();
    }

    bool ensureStagingTextureLocked(UINT width, UINT height) {
        if (stagingTex_ && stagingW_ == width && stagingH_ == height) {
            return true;
        }
        stagingTex_.Reset();
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width = width;
        desc.Height = height;
        desc.MipLevels = 1;
        desc.ArraySize = 1;
        desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        desc.SampleDesc.Count = 1;
        desc.Usage = D3D11_USAGE_STAGING;
        desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        if (FAILED(d3dDevice_->CreateTexture2D(&desc, nullptr, &stagingTex_)) || !stagingTex_) {
            stagingW_ = 0;
            stagingH_ = 0;
            return false;
        }
        stagingW_ = width;
        stagingH_ = height;
        return true;
    }

    struct BgraBuffer {
        std::vector<uint8_t> data{};
        int32_t width{0};
        int32_t height{0};
        int32_t stride{0};
    };

    struct GpuPoolSlot {
        ComPtr<ID3D11Texture2D> tex{};
        HANDLE sharedHandle{nullptr};
    };

    struct GpuSnapshot {
        GpuFrameHandle handle{};
        int32_t width{0};
        int32_t height{0};
    };

    bool ensureGpuPoolLocked(UINT width, UINT height) {
        if (gpuPool_[0].tex && gpuPoolW_ == width && gpuPoolH_ == height) {
            return true;
        }
        for (auto& slot : gpuPool_) {
            slot.tex.Reset();
            slot.sharedHandle = nullptr;
        }
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width = width;
        desc.Height = height;
        desc.MipLevels = 1;
        desc.ArraySize = 1;
        desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        desc.SampleDesc.Count = 1;
        desc.Usage = D3D11_USAGE_DEFAULT;
        desc.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
        desc.MiscFlags = D3D11_RESOURCE_MISC_SHARED;

        for (auto& slot : gpuPool_) {
            HRESULT hr = d3dDevice_->CreateTexture2D(&desc, nullptr, &slot.tex);
            if (FAILED(hr) || !slot.tex) {
                desc.MiscFlags = 0;
                hr = d3dDevice_->CreateTexture2D(&desc, nullptr, &slot.tex);
                if (FAILED(hr) || !slot.tex) {
                    gpuPoolW_ = 0;
                    gpuPoolH_ = 0;
                    return false;
                }
            }
            ComPtr<IDXGIResource> dxgiRes;
            if (SUCCEEDED(slot.tex.As(&dxgiRes)) && dxgiRes) {
                dxgiRes->GetSharedHandle(&slot.sharedHandle);
            }
        }
        gpuPoolW_ = width;
        gpuPoolH_ = height;
        gpuPoolIdx_ = 0;
        return true;
    }

    void onFrameArrived(ABI::Windows::Graphics::Capture::IDirect3D11CaptureFramePool* sender) {
        if (!running_.load(std::memory_order_acquire) || !sender) {
            return;
        }

        std::lock_guard<std::mutex> lock(stateMutex_);
        if (!running_.load(std::memory_order_acquire) || !d3dDevice_ || !d3dContext_ || !framePool_) {
            return;
        }

        ComPtr<ABI::Windows::Graphics::Capture::IDirect3D11CaptureFrame> frame;
        if (FAILED(sender->TryGetNextFrame(&frame)) || !frame) {
            return;
        }

        ABI::Windows::Graphics::SizeInt32 contentSize{};
        if (FAILED(frame->get_ContentSize(&contentSize)) || contentSize.Width <= 0 || contentSize.Height <= 0) {
            return;
        }

        const bool sizeChanged = (contentSize.Width != poolSize_.Width || contentSize.Height != poolSize_.Height);

        ComPtr<ABI::Windows::Graphics::DirectX::Direct3D11::IDirect3DSurface> surface;
        if (SUCCEEDED(frame->get_Surface(&surface)) && surface) {
            ComPtr<Windows::Graphics::DirectX::Direct3D11::IDirect3DDxgiInterfaceAccess> access;
            if (SUCCEEDED(surface.As(&access)) && access) {
                ComPtr<ID3D11Texture2D> srcTex;
                if (SUCCEEDED(access->GetInterface(IID_PPV_ARGS(&srcTex))) && srcTex) {
                    D3D11_TEXTURE2D_DESC srcDesc{};
                    srcTex->GetDesc(&srcDesc);

                    const UINT copyW = std::min<UINT>(static_cast<UINT>(contentSize.Width), srcDesc.Width);
                    const UINT copyH = std::min<UINT>(static_cast<UINT>(contentSize.Height), srcDesc.Height);
                    if (copyW > 0 && copyH > 0 && ensureGpuPoolLocked(copyW, copyH)) {
                        // Zero-copy GPU-only path: VRAM -> VRAM copy, zero CPU readback
                        D3D11_BOX box{0, 0, 0, copyW, copyH, 1};
                        auto& slot = gpuPool_[gpuPoolIdx_];
                        gpuPoolIdx_ = (gpuPoolIdx_ + 1) % gpuPool_.size();
                        d3dContext_->CopySubresourceRegion(slot.tex.Get(), 0, 0, 0, 0, srcTex.Get(), 0, &box);
                        latestGpuFrame_.handle = makeD3D11GpuHandle(
                            d3dDevice_.Get(), slot.tex.Get(), 0, PixelFormat::BGRA, slot.sharedHandle);
                        latestGpuFrame_.width = static_cast<int32_t>(copyW);
                        latestGpuFrame_.height = static_cast<int32_t>(copyH);
                        frameCv_.notify_all();
                    }
                }
            }
        }

        // Explicitly close the frame before potentially recreating the pool.
        ComPtr<ABI::Windows::Foundation::IClosable> frameClosable;
        if (SUCCEEDED(frame.As(&frameClosable)) && frameClosable) {
            frameClosable->Close();
        }
        frame.Reset();

        if (sizeChanged && framePool_ && winrtDevice_) {
            poolSize_ = contentSize;
            framePool_->Recreate(
                winrtDevice_.Get(),
                ABI::Windows::Graphics::DirectX::DirectXPixelFormat_B8G8R8A8UIntNormalized,
                2,
                poolSize_);
        }
    }

    void runEmitLoop() {
        const auto framePeriod = std::chrono::microseconds(1'000'000 / std::max(1, config_.fps));

        // Wait for the initial WGC GPU frame to arrive
        {
            std::unique_lock<std::mutex> lock(stateMutex_);
            frameCv_.wait(lock, [this]() {
                return latestGpuFrame_.handle.isValid() ||
                       !running_.load(std::memory_order_acquire);
            });
        }

        auto nextTick = std::chrono::steady_clock::now();
        int64_t frameIndex = 0;

        while (running_.load(std::memory_order_acquire)) {
            GpuSnapshot gpuSnap{};
            {
                std::lock_guard<std::mutex> lock(stateMutex_);
                gpuSnap = latestGpuFrame_;
            }
            if (gpuSnap.handle.isValid() && gpuSnap.width > 0 && gpuSnap.height > 0) {
                const int64_t ptsUs = frameIndex * framePeriod.count();
                const auto view = RawVideoFrameView::fromGpu(
                    std::move(gpuSnap.handle), gpuSnap.width, gpuSnap.height, ptsUs);
                if (callback_) {
                    callback_(view, ptsUs);
                }
                ++frameIndex;
            }

            nextTick += framePeriod;
            const auto now = std::chrono::steady_clock::now();
            if (nextTick > now) {
                std::unique_lock<std::mutex> lock(stateMutex_);
                frameCv_.wait_until(lock, nextTick, [this]() {
                    return !running_.load(std::memory_order_acquire);
                });
            } else {
                nextTick = now;
            }
        }
    }

    VideoCaptureConfig config_{};
    CaptureTarget target_{};
    bool opened_{false};

    std::unique_ptr<ScopedRoInit> roInit_{};
    ComPtr<ID3D11Device> d3dDevice_{};
    ComPtr<ID3D11DeviceContext> d3dContext_{};
    ComPtr<ID3D11Texture2D> stagingTex_{};
    UINT stagingW_{0};
    UINT stagingH_{0};
    std::array<GpuPoolSlot, 3> gpuPool_{};
    UINT gpuPoolW_{0};
    UINT gpuPoolH_{0};
    size_t gpuPoolIdx_{0};

    ComPtr<ABI::Windows::Graphics::DirectX::Direct3D11::IDirect3DDevice> winrtDevice_{};
    ComPtr<ABI::Windows::Graphics::Capture::IGraphicsCaptureItem> captureItem_{};
    ComPtr<ABI::Windows::Graphics::Capture::IDirect3D11CaptureFramePoolStatics2> framePoolStatics_{};
    ComPtr<ABI::Windows::Graphics::Capture::IDirect3D11CaptureFramePool> framePool_{};
    ComPtr<ABI::Windows::Graphics::Capture::IGraphicsCaptureSession> session_{};
    ComPtr<WgcFrameArrivedHandler> handler_{};
    EventRegistrationToken frameArrivedToken_{};
    bool tokenRegistered_{false};
    ABI::Windows::Graphics::SizeInt32 poolSize_{};

    std::mutex stateMutex_{};
    std::condition_variable frameCv_{};
    std::shared_ptr<BgraBuffer> latestFrame_{};
    std::shared_ptr<BgraBuffer> spareFrame_{};
    GpuSnapshot latestGpuFrame_{};

    std::atomic<bool> running_{false};
    std::thread worker_{};
    FrameHandler callback_{};
};

// ===========================================================================
// Backend 2: Windows DXGI Desktop Duplication (DDA)
// ===========================================================================
class WinDxgiScreenCapturer final : public WinScreenCapturer {
public:
    ~WinDxgiScreenCapturer() override { close(); }

    std::string_view backendName() const noexcept override { return "dxgi"; }

    Status open(const VideoCaptureConfig& config) override {
        close();

        CaptureTarget target{};
        if (auto st = resolveCaptureTarget(config, target); !st) {
            return st;
        }
        if (target.isWindow) {
            return Status::Error(-1, "DXGI Desktop Duplication only supports monitor capture (not window HWND); "
                                     "use ScreenCaptureBackend::WGC or GDI for windows");
        }

        config_ = config;
        target_ = target;

        if (auto st = initDuplication(); !st) {
            close();
            return st;
        }

        opened_ = true;
        return Status::Ok();
    }

    Status start(FrameHandler onFrame) override {
        if (!opened_) {
            return Status::Error(-1, "DXGI capturer is not open");
        }
        if (!onFrame) {
            return Status::Error(-1, "DXGI capturer requires a frame callback");
        }
        if (running_.load(std::memory_order_acquire)) {
            return Status::Ok();
        }

        callback_ = std::move(onFrame);
        running_.store(true, std::memory_order_release);
        worker_ = std::thread([this]() { runLoop(); });
        return Status::Ok();
    }

    void stop() noexcept override {
        running_.store(false, std::memory_order_release);
        sleepCv_.notify_all();
        if (worker_.joinable()) {
            worker_.join();
        }
        callback_ = nullptr;
    }

    void close() noexcept override {
        stop();
        releaseDuplication();
        desktopBgra_.clear();
        emitBgra_.clear();
        pointerShape_.clear();
        hasDesktopFrame_ = false;
        pointerVisible_ = false;
        opened_ = false;
    }

private:
    void releaseDuplication() noexcept {
        duplication_.Reset();
        stagingTex_.Reset();
        for (auto& slot : gpuPool_) {
            slot.tex.Reset();
            slot.sharedHandle = nullptr;
        }
        latestGpuHandle_ = {};
        output1_.Reset();
        d3dContext_.Reset();
        d3dDevice_.Reset();
        desktopW_ = 0;
        desktopH_ = 0;
    }

    Status initDuplication() {
        releaseDuplication();

        ComPtr<IDXGIFactory1> factory;
        HRESULT hr = CreateDXGIFactory1(IID_PPV_ARGS(&factory));
        if (FAILED(hr) || !factory) {
            return Status::Error(static_cast<int>(hr), "DXGI CreateDXGIFactory1 failed: " + hrToString(hr));
        }

        ComPtr<IDXGIAdapter1> matchedAdapter;
        ComPtr<IDXGIOutput> matchedOutput;

        for (UINT a = 0;; ++a) {
            ComPtr<IDXGIAdapter1> adapter;
            if (factory->EnumAdapters1(a, &adapter) == DXGI_ERROR_NOT_FOUND) {
                break;
            }
            if (!adapter) continue;

            for (UINT o = 0;; ++o) {
                ComPtr<IDXGIOutput> output;
                if (adapter->EnumOutputs(o, &output) == DXGI_ERROR_NOT_FOUND) {
                    break;
                }
                if (!output) continue;

                DXGI_OUTPUT_DESC desc{};
                if (SUCCEEDED(output->GetDesc(&desc)) && desc.Monitor == target_.monitor.handle) {
                    matchedAdapter = adapter;
                    matchedOutput = output;
                    break;
                }
            }
            if (matchedOutput) break;
        }

        if (!matchedAdapter || !matchedOutput) {
            return Status::Error(-1, "DXGI could not locate an IDXGIOutput matching target monitor");
        }

        // Reuse SharedD3D11Context if the matched adapter matches the shared device LUID
        // so DXGI frames share the same D3D11 device with MF encoder & D3D11 renderer.
        DXGI_ADAPTER_DESC1 adapterDesc{};
        matchedAdapter->GetDesc1(&adapterDesc);
        auto& sharedD3D = SharedD3D11Context::instance();
        if (sharedD3D.ensure().ok() &&
            sharedD3D.adapterLuid().LowPart == adapterDesc.AdapterLuid.LowPart &&
            sharedD3D.adapterLuid().HighPart == adapterDesc.AdapterLuid.HighPart) {
            d3dDevice_ = sharedD3D.device();
            d3dContext_ = sharedD3D.context();
        } else {
            static constexpr D3D_FEATURE_LEVEL kLevels[] = {
                D3D_FEATURE_LEVEL_11_1,
                D3D_FEATURE_LEVEL_11_0,
                D3D_FEATURE_LEVEL_10_1,
                D3D_FEATURE_LEVEL_10_0,
            };
            D3D_FEATURE_LEVEL actualLevel{};
            hr = D3D11CreateDevice(
                matchedAdapter.Get(),
                D3D_DRIVER_TYPE_UNKNOWN,
                nullptr,
                D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                kLevels,
                static_cast<UINT>(std::size(kLevels)),
                D3D11_SDK_VERSION,
                &d3dDevice_,
                &actualLevel,
                &d3dContext_);
            if (FAILED(hr) || !d3dDevice_ || !d3dContext_) {
                return Status::Error(static_cast<int>(hr), "DXGI D3D11CreateDevice failed: " + hrToString(hr));
            }
            ComPtr<ID3D10Multithread> mt;
            if (SUCCEEDED(d3dDevice_.As(&mt)) && mt) {
                mt->SetMultithreadProtected(TRUE);
            }
        }

        hr = matchedOutput.As(&output1_);
        if (FAILED(hr) || !output1_) {
            return Status::Error(static_cast<int>(hr), "DXGI QueryInterface(IDXGIOutput1) failed: " + hrToString(hr));
        }

        hr = output1_->DuplicateOutput(d3dDevice_.Get(), &duplication_);
        if (FAILED(hr) || !duplication_) {
            return Status::Error(static_cast<int>(hr),
                                 "DXGI IDXGIOutput1::DuplicateOutput failed: " + hrToString(hr));
        }

        DXGI_OUTDUPL_DESC dupDesc{};
        duplication_->GetDesc(&dupDesc);
        desktopW_ = static_cast<int32_t>(dupDesc.ModeDesc.Width);
        desktopH_ = static_cast<int32_t>(dupDesc.ModeDesc.Height);
        if (desktopW_ <= 0 || desktopH_ <= 0) {
            return Status::Error(-1, "DXGI duplication returned invalid desktop dimensions");
        }

        D3D11_TEXTURE2D_DESC gpuDesc{};
        gpuDesc.Width = static_cast<UINT>(desktopW_);
        gpuDesc.Height = static_cast<UINT>(desktopH_);
        gpuDesc.MipLevels = 1;
        gpuDesc.ArraySize = 1;
        gpuDesc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        gpuDesc.SampleDesc.Count = 1;
        gpuDesc.Usage = D3D11_USAGE_DEFAULT;
        gpuDesc.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
        gpuDesc.MiscFlags = D3D11_RESOURCE_MISC_SHARED;

        for (auto& slot : gpuPool_) {
            hr = d3dDevice_->CreateTexture2D(&gpuDesc, nullptr, &slot.tex);
            if (FAILED(hr) || !slot.tex) {
                gpuDesc.MiscFlags = 0;
                hr = d3dDevice_->CreateTexture2D(&gpuDesc, nullptr, &slot.tex);
                if (FAILED(hr) || !slot.tex) {
                    return Status::Error(static_cast<int>(hr),
                                         "DXGI CreateTexture2D(gpuPool) failed: " + hrToString(hr));
                }
            }
            ComPtr<IDXGIResource> dxgiRes;
            if (SUCCEEDED(slot.tex.As(&dxgiRes)) && dxgiRes) {
                dxgiRes->GetSharedHandle(&slot.sharedHandle);
            }
        }
        gpuPoolIdx_ = 0;

        return Status::Ok();
    }

    void updatePointer(const DXGI_OUTDUPL_FRAME_INFO& info) {
        if (info.LastMouseUpdateTime.QuadPart == 0) {
            return;
        }
        pointerVisible_ = (info.PointerPosition.Visible != FALSE);
        pointerX_ = info.PointerPosition.Position.x;
        pointerY_ = info.PointerPosition.Position.y;

        if (info.PointerShapeBufferSize > 0) {
            pointerShape_.resize(info.PointerShapeBufferSize);
            UINT required = 0;
            const HRESULT hr = duplication_->GetFramePointerShape(
                info.PointerShapeBufferSize, pointerShape_.data(), &required, &pointerShapeInfo_);
            if (FAILED(hr)) {
                pointerShape_.clear();
            }
        }
    }

    void blendPointerOnto(uint8_t* bgra, int32_t w, int32_t h) const {
        if (!pointerVisible_ || pointerShape_.empty() || pointerShapeInfo_.Width == 0 ||
            pointerShapeInfo_.Height == 0) {
            return;
        }

        const int32_t ptrW = static_cast<int32_t>(pointerShapeInfo_.Width);
        const int32_t ptrH = (pointerShapeInfo_.Type == DXGI_OUTDUPL_POINTER_SHAPE_TYPE_MONOCHROME)
                                 ? static_cast<int32_t>(pointerShapeInfo_.Height / 2)
                                 : static_cast<int32_t>(pointerShapeInfo_.Height);
        const uint32_t pitch = pointerShapeInfo_.Pitch;

        for (int32_t row = 0; row < ptrH; ++row) {
            const int32_t dstY = pointerY_ + row;
            if (dstY < 0 || dstY >= h) continue;
            uint8_t* dstRow = bgra + static_cast<size_t>(dstY) * static_cast<size_t>(w) * 4;

            for (int32_t col = 0; col < ptrW; ++col) {
                const int32_t dstX = pointerX_ + col;
                if (dstX < 0 || dstX >= w) continue;
                uint8_t* dstPx = dstRow + static_cast<size_t>(dstX) * 4;

                if (pointerShapeInfo_.Type == DXGI_OUTDUPL_POINTER_SHAPE_TYPE_COLOR) {
                    const size_t idx = static_cast<size_t>(row) * pitch + static_cast<size_t>(col) * 4;
                    if (idx + 3 >= pointerShape_.size()) continue;
                    const uint8_t b = pointerShape_[idx + 0];
                    const uint8_t g = pointerShape_[idx + 1];
                    const uint8_t r = pointerShape_[idx + 2];
                    const uint8_t a = pointerShape_[idx + 3];
                    if (a == 255) {
                        dstPx[0] = b;
                        dstPx[1] = g;
                        dstPx[2] = r;
                        dstPx[3] = 255;
                    } else if (a > 0) {
                        const uint32_t invA = 255u - a;
                        dstPx[0] = static_cast<uint8_t>((b * a + dstPx[0] * invA) / 255u);
                        dstPx[1] = static_cast<uint8_t>((g * a + dstPx[1] * invA) / 255u);
                        dstPx[2] = static_cast<uint8_t>((r * a + dstPx[2] * invA) / 255u);
                        dstPx[3] = 255;
                    }
                } else if (pointerShapeInfo_.Type == DXGI_OUTDUPL_POINTER_SHAPE_TYPE_MASKED_COLOR) {
                    const size_t idx = static_cast<size_t>(row) * pitch + static_cast<size_t>(col) * 4;
                    if (idx + 3 >= pointerShape_.size()) continue;
                    const uint8_t b = pointerShape_[idx + 0];
                    const uint8_t g = pointerShape_[idx + 1];
                    const uint8_t r = pointerShape_[idx + 2];
                    const uint8_t mask = pointerShape_[idx + 3];
                    if (mask != 0) {
                        dstPx[0] ^= b;
                        dstPx[1] ^= g;
                        dstPx[2] ^= r;
                    } else {
                        dstPx[0] = b;
                        dstPx[1] = g;
                        dstPx[2] = r;
                        dstPx[3] = 255;
                    }
                } else if (pointerShapeInfo_.Type == DXGI_OUTDUPL_POINTER_SHAPE_TYPE_MONOCHROME) {
                    const uint8_t bitMask = static_cast<uint8_t>(0x80u >> (col & 7));
                    const size_t andIdx = static_cast<size_t>(row) * pitch + static_cast<size_t>(col / 8);
                    const size_t xorIdx = static_cast<size_t>(row + ptrH) * pitch + static_cast<size_t>(col / 8);
                    if (xorIdx >= pointerShape_.size()) continue;
                    const bool andBit = (pointerShape_[andIdx] & bitMask) != 0;
                    const bool xorBit = (pointerShape_[xorIdx] & bitMask) != 0;
                    if (!andBit && !xorBit) {
                        dstPx[0] = dstPx[1] = dstPx[2] = 0;
                        dstPx[3] = 255;
                    } else if (!andBit && xorBit) {
                        dstPx[0] = dstPx[1] = dstPx[2] = 255;
                        dstPx[3] = 255;
                    } else if (andBit && xorBit) {
                        dstPx[0] ^= 0xFF;
                        dstPx[1] ^= 0xFF;
                        dstPx[2] ^= 0xFF;
                    }
                }
            }
        }
    }

    void waitUntil(std::chrono::steady_clock::time_point target) {
        std::unique_lock<std::mutex> lock(sleepMutex_);
        sleepCv_.wait_until(lock, target, [this]() {
            return !running_.load(std::memory_order_acquire);
        });
    }

    void runLoop() {
        const auto framePeriod = std::chrono::microseconds(1'000'000 / std::max(1, config_.fps));
        const UINT waitMs = static_cast<UINT>(std::clamp<int64_t>(framePeriod.count() / 1000, 1, 50));
        auto nextTick = std::chrono::steady_clock::now();
        int64_t frameIndex = 0;

        while (running_.load(std::memory_order_acquire)) {
            if (!duplication_) {
                if (!initDuplication().ok()) {
                    waitUntil(std::chrono::steady_clock::now() + std::chrono::milliseconds(100));
                    continue;
                }
            }

            DXGI_OUTDUPL_FRAME_INFO frameInfo{};
            ComPtr<IDXGIResource> desktopRes;
            const HRESULT hr = duplication_->AcquireNextFrame(hasDesktopFrame_ ? waitMs : 200,
                                                              &frameInfo, &desktopRes);
            if (hr == DXGI_ERROR_ACCESS_LOST) {
                releaseDuplication();
                continue;
            }

            if (SUCCEEDED(hr)) {
                if (config_.captureCursor) {
                    updatePointer(frameInfo);
                }

                if (desktopRes && (!hasDesktopFrame_ || frameInfo.LastPresentTime.QuadPart != 0 ||
                                   frameInfo.AccumulatedFrames > 0)) {
                    ComPtr<ID3D11Texture2D> srcTex;
                    if (SUCCEEDED(desktopRes.As(&srcTex)) && srcTex && gpuPool_[0].tex) {
                        // Zero-copy GPU-only path: VRAM -> VRAM copy, zero CPU readback
                        auto& slot = gpuPool_[gpuPoolIdx_];
                        gpuPoolIdx_ = (gpuPoolIdx_ + 1) % gpuPool_.size();
                        d3dContext_->CopyResource(slot.tex.Get(), srcTex.Get());
                        latestGpuHandle_ = makeD3D11GpuHandle(
                            d3dDevice_.Get(), slot.tex.Get(), 0, PixelFormat::BGRA, slot.sharedHandle);
                        hasDesktopFrame_ = true;
                    }
                }
                desktopRes.Reset();
                duplication_->ReleaseFrame();
            } else if (hr != DXGI_ERROR_WAIT_TIMEOUT) {
                // Unexpected DXGI error; backoff briefly and retry
                waitUntil(std::chrono::steady_clock::now() + std::chrono::milliseconds(20));
                continue;
            }

            if (hasDesktopFrame_ && latestGpuHandle_.isValid()) {
                const int64_t ptsUs = frameIndex * framePeriod.count();
                const auto view = RawVideoFrameView::fromGpu(
                    latestGpuHandle_, desktopW_, desktopH_, ptsUs);
                if (callback_) {
                    callback_(view, ptsUs);
                }
                ++frameIndex;
            }

            nextTick += framePeriod;
            const auto now = std::chrono::steady_clock::now();
            if (nextTick > now) {
                waitUntil(nextTick);
            } else {
                nextTick = now;
            }
        }
    }

    VideoCaptureConfig config_{};
    CaptureTarget target_{};
    bool opened_{false};

    struct GpuPoolSlot {
        ComPtr<ID3D11Texture2D> tex{};
        HANDLE sharedHandle{nullptr};
    };

    ComPtr<ID3D11Device> d3dDevice_{};
    ComPtr<ID3D11DeviceContext> d3dContext_{};
    ComPtr<IDXGIOutput1> output1_{};
    ComPtr<IDXGIOutputDuplication> duplication_{};
    ComPtr<ID3D11Texture2D> stagingTex_{};
    std::array<GpuPoolSlot, 3> gpuPool_{};
    size_t gpuPoolIdx_{0};
    GpuFrameHandle latestGpuHandle_{};

    int32_t desktopW_{0};
    int32_t desktopH_{0};
    std::vector<uint8_t> desktopBgra_{};
    std::vector<uint8_t> emitBgra_{};
    bool hasDesktopFrame_{false};

    std::vector<uint8_t> pointerShape_{};
    DXGI_OUTDUPL_POINTER_SHAPE_INFO pointerShapeInfo_{};
    bool pointerVisible_{false};
    int32_t pointerX_{0};
    int32_t pointerY_{0};

    std::atomic<bool> running_{false};
    std::mutex sleepMutex_{};
    std::condition_variable sleepCv_{};
    std::thread worker_{};
    FrameHandler callback_{};
};

// ===========================================================================
// Backend 3: Windows Native GDI (BitBlt / PrintWindow)
// ===========================================================================
class WinGdiScreenCapturer final : public WinScreenCapturer {
public:
    ~WinGdiScreenCapturer() override { close(); }

    std::string_view backendName() const noexcept override { return "gdi"; }

    Status open(const VideoCaptureConfig& config) override {
        close();

        CaptureTarget target{};
        if (auto st = resolveCaptureTarget(config, target); !st) {
            return st;
        }

        int32_t w = 0;
        int32_t h = 0;
        if (target.isWindow) {
            RECT rc{};
            if (!GetWindowRect(target.hwnd, &rc)) {
                return Status::Error(-1, "GDI GetWindowRect failed for target HWND");
            }
            w = static_cast<int32_t>(rc.right - rc.left);
            h = static_cast<int32_t>(rc.bottom - rc.top);
        } else {
            w = static_cast<int32_t>(target.monitor.rect.right - target.monitor.rect.left);
            h = static_cast<int32_t>(target.monitor.rect.bottom - target.monitor.rect.top);
        }
        if (w <= 0 || h <= 0) {
            return Status::Error(-1, "GDI capture target has invalid dimensions");
        }

        config_ = config;
        target_ = target;
        if (!allocateDib(w, h)) {
            close();
            return Status::Error(-1, "GDI CreateDIBSection failed");
        }

        opened_ = true;
        return Status::Ok();
    }

    Status start(FrameHandler onFrame) override {
        if (!opened_) {
            return Status::Error(-1, "GDI capturer is not open");
        }
        if (!onFrame) {
            return Status::Error(-1, "GDI capturer requires a frame callback");
        }
        if (running_.load(std::memory_order_acquire)) {
            return Status::Ok();
        }

        callback_ = std::move(onFrame);
        running_.store(true, std::memory_order_release);
        worker_ = std::thread([this]() { runLoop(); });
        return Status::Ok();
    }

    void stop() noexcept override {
        running_.store(false, std::memory_order_release);
        sleepCv_.notify_all();
        if (worker_.joinable()) {
            worker_.join();
        }
        callback_ = nullptr;
    }

    void close() noexcept override {
        stop();
        releaseDib();
        opened_ = false;
    }

private:
    bool allocateDib(int32_t w, int32_t h) {
        if (memDc_ && dibBitmap_ && dibW_ == w && dibH_ == h && dibBits_ != nullptr) {
            return true;
        }
        releaseDib();

        HDC screenDc = GetDC(nullptr);
        if (!screenDc) return false;
        memDc_ = CreateCompatibleDC(screenDc);
        ReleaseDC(nullptr, screenDc);
        if (!memDc_) return false;

        BITMAPINFO bmi{};
        bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bmi.bmiHeader.biWidth = w;
        bmi.bmiHeader.biHeight = -h; // Top-down BGRA
        bmi.bmiHeader.biPlanes = 1;
        bmi.bmiHeader.biBitCount = 32;
        bmi.bmiHeader.biCompression = BI_RGB;

        void* bits = nullptr;
        dibBitmap_ = CreateDIBSection(memDc_, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
        if (!dibBitmap_ || !bits) {
            releaseDib();
            return false;
        }
        oldBitmap_ = SelectObject(memDc_, dibBitmap_);
        dibBits_ = static_cast<uint8_t*>(bits);
        dibW_ = w;
        dibH_ = h;
        return true;
    }

    void releaseDib() noexcept {
        if (memDc_) {
            if (oldBitmap_) {
                SelectObject(memDc_, oldBitmap_);
                oldBitmap_ = nullptr;
            }
            if (dibBitmap_) {
                DeleteObject(dibBitmap_);
                dibBitmap_ = nullptr;
            }
            DeleteDC(memDc_);
            memDc_ = nullptr;
        }
        dibBits_ = nullptr;
        dibW_ = 0;
        dibH_ = 0;
    }

    void drawCursor(int32_t originX, int32_t originY) const {
        CURSORINFO ci{};
        ci.cbSize = sizeof(ci);
        if (!GetCursorInfo(&ci) || !(ci.flags & CURSOR_SHOWING) || !ci.hCursor) {
            return;
        }
        ICONINFO ii{};
        int32_t hotX = 0;
        int32_t hotY = 0;
        if (GetIconInfo(ci.hCursor, &ii)) {
            hotX = static_cast<int32_t>(ii.xHotspot);
            hotY = static_cast<int32_t>(ii.yHotspot);
            if (ii.hbmMask) DeleteObject(ii.hbmMask);
            if (ii.hbmColor) DeleteObject(ii.hbmColor);
        }
        const int32_t x = static_cast<int32_t>(ci.ptScreenPos.x) - originX - hotX;
        const int32_t y = static_cast<int32_t>(ci.ptScreenPos.y) - originY - hotY;
        DrawIconEx(memDc_, x, y, ci.hCursor, 0, 0, 0, nullptr, DI_NORMAL);
    }

    void waitUntil(std::chrono::steady_clock::time_point target) {
        std::unique_lock<std::mutex> lock(sleepMutex_);
        sleepCv_.wait_until(lock, target, [this]() {
            return !running_.load(std::memory_order_acquire);
        });
    }

    void runLoop() {
        const auto framePeriod = std::chrono::microseconds(1'000'000 / std::max(1, config_.fps));
        auto nextTick = std::chrono::steady_clock::now();
        int64_t frameIndex = 0;

        while (running_.load(std::memory_order_acquire)) {
            bool captured = false;
            int32_t originX = 0;
            int32_t originY = 0;

            if (target_.isWindow) {
                RECT rc{};
                if (IsWindow(target_.hwnd) && GetWindowRect(target_.hwnd, &rc)) {
                    const int32_t w = static_cast<int32_t>(rc.right - rc.left);
                    const int32_t h = static_cast<int32_t>(rc.bottom - rc.top);
                    if (w > 0 && h > 0 && allocateDib(w, h)) {
                        originX = static_cast<int32_t>(rc.left);
                        originY = static_cast<int32_t>(rc.top);
                        // PW_RENDERFULLCONTENT (0x2) captures DWM-composed windows cleanly on Win8.1+
                        if (PrintWindow(target_.hwnd, memDc_, 0x00000002u) ||
                            PrintWindow(target_.hwnd, memDc_, 0)) {
                            captured = true;
                        } else if (HDC winDc = GetWindowDC(target_.hwnd)) {
                            captured = (BitBlt(memDc_, 0, 0, w, h, winDc, 0, 0, SRCCOPY | CAPTUREBLT) != FALSE);
                            ReleaseDC(target_.hwnd, winDc);
                        }
                    }
                }
            } else {
                const int32_t x = static_cast<int32_t>(target_.monitor.rect.left);
                const int32_t y = static_cast<int32_t>(target_.monitor.rect.top);
                const int32_t w = static_cast<int32_t>(target_.monitor.rect.right - target_.monitor.rect.left);
                const int32_t h = static_cast<int32_t>(target_.monitor.rect.bottom - target_.monitor.rect.top);
                originX = x;
                originY = y;
                if (w > 0 && h > 0 && allocateDib(w, h)) {
                    if (HDC screenDc = GetDC(nullptr)) {
                        captured = (BitBlt(memDc_, 0, 0, w, h, screenDc, x, y, SRCCOPY | CAPTUREBLT) != FALSE);
                        ReleaseDC(nullptr, screenDc);
                    }
                }
            }

            if (captured && dibBits_ && dibW_ > 0 && dibH_ > 0) {
                if (config_.captureCursor) {
                    drawCursor(originX, originY);
                }
                // Only patch alpha channel when output format preserves alpha (YUV/RGB24 ignore alpha).
                if (config_.outputFormat == PixelFormat::BGRA ||
                    config_.outputFormat == PixelFormat::RGBA ||
                    config_.outputFormat == PixelFormat::ARGB) {
                    auto* px = reinterpret_cast<uint32_t*>(dibBits_);
                    const size_t pixelCount = static_cast<size_t>(dibW_) * static_cast<size_t>(dibH_);
                    for (size_t i = 0; i < pixelCount; ++i) {
                        px[i] |= 0xFF000000u;
                    }
                }

                const int64_t ptsUs = frameIndex * framePeriod.count();
                const auto view = RawVideoFrameView::fromPacked(
                    PixelFormat::BGRA, dibBits_, dibW_ * 4, dibW_, dibH_, ptsUs);
                if (callback_) {
                    callback_(view, ptsUs);
                }
                ++frameIndex;
            }

            nextTick += framePeriod;
            const auto now = std::chrono::steady_clock::now();
            if (nextTick > now) {
                waitUntil(nextTick);
            } else {
                nextTick = now;
            }
        }
    }

    VideoCaptureConfig config_{};
    CaptureTarget target_{};
    bool opened_{false};

    HDC memDc_{nullptr};
    HBITMAP dibBitmap_{nullptr};
    HGDIOBJ oldBitmap_{nullptr};
    uint8_t* dibBits_{nullptr};
    int32_t dibW_{0};
    int32_t dibH_{0};

    std::atomic<bool> running_{false};
    std::mutex sleepMutex_{};
    std::condition_variable sleepCv_{};
    std::thread worker_{};
    FrameHandler callback_{};
};

} // namespace

// ===========================================================================
// Public internal entry points
// ===========================================================================
std::vector<VideoDeviceInfo> enumerateWinScreenDevices() {
    std::vector<VideoDeviceInfo> result;
    const auto monitors = collectMonitors();
    for (size_t i = 0; i < monitors.size(); ++i) {
        const auto& m = monitors[i];
        VideoDeviceInfo info{};
        info.id = std::to_string(i);
        info.screenIndex = static_cast<int32_t>(i);
        const std::string devName = wideToUtf8(m.deviceName.c_str());
        info.name = "Display " + std::to_string(i);
        if (!devName.empty()) {
            info.name += " (" + devName + ", " +
                         std::to_string(m.physWidth) + "x" + std::to_string(m.physHeight) + ")";
        } else {
            info.name += " (" + std::to_string(m.physWidth) + "x" + std::to_string(m.physHeight) + ")";
        }
        info.sourceType = VideoSourceType::Screen;
        info.isDefault = m.isPrimary;
        result.push_back(std::move(info));
    }
    return result;
}

Status openWinScreenCapturer(const VideoCaptureConfig& config,
                             std::unique_ptr<WinScreenCapturer>& outCapturer) {
    outCapturer.reset();

    auto tryBackend = [&](ScreenCaptureBackend b, Status& err) -> std::unique_ptr<WinScreenCapturer> {
        std::unique_ptr<WinScreenCapturer> cap;
        switch (b) {
            case ScreenCaptureBackend::WGC:
                cap = std::make_unique<WinWgcScreenCapturer>();
                break;
            case ScreenCaptureBackend::DXGI:
                cap = std::make_unique<WinDxgiScreenCapturer>();
                break;
            case ScreenCaptureBackend::GDI:
                cap = std::make_unique<WinGdiScreenCapturer>();
                break;
            default:
                err = Status::Error(-1, "Unsupported ScreenCaptureBackend enum value");
                return nullptr;
        }
        err = cap->open(config);
        if (!err.ok()) {
            return nullptr;
        }
        return cap;
    };

    // Strict mode: honor user's explicit backend choice without silent fallback.
    if (config.screenBackend != ScreenCaptureBackend::Default) {
        Status err{};
        auto cap = tryBackend(config.screenBackend, err);
        if (!cap) {
            return err;
        }
        outCapturer = std::move(cap);
        return Status::Ok();
    }

    // Default mode: WGC -> DXGI -> GDI
    Status wgcErr{};
    if (auto cap = tryBackend(ScreenCaptureBackend::WGC, wgcErr)) {
        outCapturer = std::move(cap);
        return Status::Ok();
    }
    Status dxgiErr{};
    if (auto cap = tryBackend(ScreenCaptureBackend::DXGI, dxgiErr)) {
        outCapturer = std::move(cap);
        return Status::Ok();
    }
    Status gdiErr{};
    if (auto cap = tryBackend(ScreenCaptureBackend::GDI, gdiErr)) {
        outCapturer = std::move(cap);
        return Status::Ok();
    }

    return Status::Error(-1, "All Windows screen capture backends failed (WGC: " + wgcErr.message +
                                 "; DXGI: " + dxgiErr.message + "; GDI: " + gdiErr.message + ")");
}

} // namespace fluxrtc::detail

#endif // defined(_WIN32)
