//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-14
//
// End-to-end GPU zero-copy pipeline test:
//   - Windows WGC/DXGI zero-copy GPU capture (D3D11Texture)
//   - Native Media Foundation D3D11 zero-copy hardware encoder (H.264)
//   - FFmpeg D3D11VA zero-copy hardware decoder (D3D11Texture array output)
//   - Multi-backend VideoRenderer (D3D11 & OpenGL WGL_NV_DX_interop2 + CPU fallback)
//
#include <fluxrtc/fluxrtc.hpp>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <iostream>
#include <mutex>
#include <string>
#include <vector>

#define FLUX_CHECK(cond)                                                                 \
    do {                                                                                 \
        if (!(cond)) {                                                                   \
            std::cerr << "[FAIL] " << __FILE__ << ":" << __LINE__ << ": " #cond << "\n"; \
            std::abort();                                                                \
        }                                                                                \
    } while (0)

namespace {

using namespace fluxrtc;
using namespace std::chrono_literals;

void testRendererErrorGuards() {
    VideoRenderer renderer;
    VideoRendererConfig cfg{};
    cfg.nativeWindow = 0;
    FLUX_CHECK(!renderer.open(cfg).ok());

#if defined(_WIN32)
    cfg.nativeWindow = 1;
    cfg.backend = VideoRendererBackend::Metal;
    FLUX_CHECK(!renderer.open(cfg).ok());
#elif defined(__APPLE__)
    cfg.nativeWindow = 1;
    cfg.backend = VideoRendererBackend::D3D11;
    FLUX_CHECK(!renderer.open(cfg).ok());
#endif
}

#if defined(_WIN32)
struct HiddenTestWindow {
    HWND hwnd{nullptr};

    HiddenTestWindow(int32_t w, int32_t h) {
        HINSTANCE hInst = GetModuleHandleW(nullptr);
        static const wchar_t* kClassName = L"FluxRtcZeroCopyTestWnd";
        static bool registered = false;
        if (!registered) {
            WNDCLASSW wc{};
            wc.lpfnWndProc = DefWindowProcW;
            wc.hInstance = hInst;
            wc.lpszClassName = kClassName;
            wc.style = CS_OWNDC;
            RegisterClassW(&wc);
            registered = true;
        }
        hwnd = CreateWindowExW(0, kClassName, L"FluxRTC Test", WS_OVERLAPPEDWINDOW,
                               0, 0, w, h, nullptr, nullptr, hInst, nullptr);
    }

    ~HiddenTestWindow() {
        if (hwnd) {
            DestroyWindow(hwnd);
            hwnd = nullptr;
        }
    }
};

void testWindowsFullZeroCopyPipeline(ScreenCaptureBackend capBackend,
                                     const char* capName,
                                     VideoRendererBackend renBackend,
                                     const char* renName) {
    HiddenTestWindow wnd(640, 360);
    FLUX_CHECK(wnd.hwnd != nullptr);

    // 1. Open Windows screen capture (WGC / DXGI automatically deliver zero-copy GPU textures)
    VideoCapture cap;
    VideoCaptureConfig capCfg{};
    capCfg.sourceType = VideoSourceType::Screen;
    capCfg.screenBackend = capBackend;
    capCfg.screenIndex = 0;
    capCfg.width = 640;
    capCfg.height = 360;
    capCfg.fps = 30;
    capCfg.outputFormat = PixelFormat::NV12;

    const Status capOpen = cap.open(capCfg);
    if (!capOpen.ok()) {
        std::cout << "[warn] capture backend '" << capName << "' open failed: " << capOpen.message << "\n";
        return;
    }
    FLUX_CHECK(cap.activeBackendName() == capName);

    // 2. Open hardware encoder (automatically uses native MF D3D11 zero-copy for GPU frames)
    VideoEncoder enc;
    VideoEncoderConfig encCfg{};
    encCfg.codec = VideoCodec::H264;
    encCfg.width = 640;
    encCfg.height = 360;
    encCfg.fps = 30;
    encCfg.bitrateBps = 1'500'000;
    encCfg.gopSize = 30;
    encCfg.preferHardware = true;
    encCfg.lowLatency = true;
    FLUX_CHECK(enc.open(encCfg).ok());
    std::cout << "[info] encoder(" << capName << "->" << renName << "): " << enc.activeCodecName()
              << " hw=" << (enc.isHardwareAccelerated() ? "yes" : "no") << "\n";

    // 3. Open hardware decoder (defaults to preferHardware = true -> D3D11VA zero-copy GPU output)
    VideoDecoder dec;
    VideoDecoderConfig decCfg{};
    decCfg.codec = VideoCodec::H264;
    decCfg.outputFormat = PixelFormat::NV12;
    FLUX_CHECK(dec.open(decCfg).ok());
    std::cout << "[info] decoder(" << capName << "->" << renName << "): " << dec.activeCodecName()
              << " hw=" << (dec.isHardwareAccelerated() ? "yes" : "no") << "\n";

    // 4. Open multi-backend renderer (D3D11 or OpenGL)
    VideoRenderer renderer;
    VideoRendererConfig renCfg{};
    renCfg.backend = renBackend;
    renCfg.nativeWindow = reinterpret_cast<uintptr_t>(wnd.hwnd);
    renCfg.viewportWidth = 640;
    renCfg.viewportHeight = 360;
    renCfg.scaleMode = RenderScaleMode::AspectFit;
    renCfg.vsync = false;
    FLUX_CHECK(renderer.open(renCfg).ok());
    FLUX_CHECK(renderer.activeBackendName() == renName);

    // 5. Capture -> Encode -> Decode -> Render in a single zero-copy GPU loop
    std::mutex mtx;
    std::condition_variable cv;
    int capCount = 0;
    int gpuCapCount = 0;
    int encodedPkts = 0;
    int gpuDecCount = 0;
    int renderedFrames = 0;
    bool rendererUsedZeroCopy = false;

    FLUX_CHECK(cap.start([&](const RawVideoFrameView& raw) {
        std::lock_guard<std::mutex> lock(mtx);
        if (renderedFrames >= 5) {
            return;
        }
        FLUX_CHECK(raw.isValid());
        ++capCount;
        if (raw.isGpu()) {
            FLUX_CHECK(raw.gpu.type == FrameMemoryType::D3D11Texture);
            ++gpuCapCount;
        } else {
            // Software WARP adapter (e.g. headless CI) lacks ID3D11VideoProcessor and falls back to CPU scaling
            FLUX_CHECK(!dec.isHardwareAccelerated());
        }

        std::vector<EncodedVideoPacket> pkts;
        Status encSt = enc.encode(raw, pkts);
        if (!encSt.ok()) {
            std::cerr << "[FAIL] encode failed: " << encSt.message << "\n";
            std::abort();
        }

        for (const auto& pkt : pkts) {
            ++encodedPkts;
            std::vector<RawVideoFrame> decoded;
            Status decSt = dec.decode(pkt.asFrameView(), decoded);
            if (!decSt.ok()) {
                std::cerr << "[FAIL] decode failed: " << decSt.message << "\n";
                std::abort();
            }
            for (const auto& df : decoded) {
                FLUX_CHECK(!df.empty());
                if (dec.isHardwareAccelerated()) {
                    FLUX_CHECK(df.isGpu());
                    FLUX_CHECK(df.gpu().type == FrameMemoryType::D3D11Texture);
                    ++gpuDecCount;
                }
                Status renSt = renderer.render(df.view());
                if (!renSt.ok()) {
                    std::cerr << "[FAIL] render(" << renName << ") failed: " << renSt.message << "\n";
                    std::abort();
                }
                if (renderer.isZeroCopyActive()) {
                    rendererUsedZeroCopy = true;
                }
                ++renderedFrames;
            }
        }

        if (renderedFrames >= 5) {
            cv.notify_all();
        }
    }).ok());

    {
        std::unique_lock<std::mutex> lock(mtx);
        FLUX_CHECK(cv.wait_for(lock, 5s, [&] { return renderedFrames >= 5; }));
    }

    cap.close();

    // Flush remaining frames cleanly
    std::vector<EncodedVideoPacket> tailPkts;
    FLUX_CHECK(enc.flush(tailPkts).ok());
    for (const auto& pkt : tailPkts) {
        std::vector<RawVideoFrame> decoded;
        FLUX_CHECK(dec.decode(pkt.asFrameView(), decoded).ok());
        for (const auto& df : decoded) {
            FLUX_CHECK(renderer.render(df.view()).ok());
        }
    }

    // Also verify CPU RawVideoFrame rendering works cleanly on this renderer backend
    RawVideoFrame cpuFrame = RawVideoFrame::create(PixelFormat::I420, 320, 180, 0);
    FLUX_CHECK(renderer.render(cpuFrame.view()).ok());
    FLUX_CHECK(!renderer.isZeroCopyActive());

    // Verify resize works cleanly
    FLUX_CHECK(renderer.resize(800, 450).ok());
    FLUX_CHECK(renderer.render(cpuFrame.view()).ok());

    renderer.close();
    dec.close();
    enc.close();

    std::cout << "[info] zero-copy pipeline (" << capName << " -> " << renName << "): "
              << "cap=" << capCount << " gpuCap=" << gpuCapCount << " pkts=" << encodedPkts
              << " gpuDec=" << gpuDecCount << " rendered=" << renderedFrames
              << " renZeroCopy=" << (rendererUsedZeroCopy ? "yes" : "no") << "\n";

    FLUX_CHECK(capCount > 0);
    FLUX_CHECK(encodedPkts > 0);
    FLUX_CHECK(renderedFrames >= 5);
    if (dec.isHardwareAccelerated()) {
        FLUX_CHECK(gpuCapCount > 0);
        FLUX_CHECK(gpuDecCount > 0);
        if (renBackend == VideoRendererBackend::D3D11) {
            FLUX_CHECK(rendererUsedZeroCopy);
        }
    }
}
#endif

} // namespace

int main() {
    testRendererErrorGuards();
#if defined(_WIN32)
    testWindowsFullZeroCopyPipeline(
        ScreenCaptureBackend::WGC, "wgc",
        VideoRendererBackend::D3D11, "d3d11");
    testWindowsFullZeroCopyPipeline(
        ScreenCaptureBackend::DXGI, "dxgi",
        VideoRendererBackend::OpenGL, "opengl");
#endif
    std::cout << "[PASS] test_zero_copy_pipeline (all checks passed)\n";
    return 0;
}
