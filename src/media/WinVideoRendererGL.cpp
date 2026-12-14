//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-14
//
#if defined(_WIN32)

#include "VideoRendererBackend.hpp"
#include "WinD3D11Context.hpp"

#include <fluxrtc/video_converter.hpp>

#include <GL/gl.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>

namespace fluxrtc::detail {

namespace {

using Microsoft::WRL::ComPtr;

#ifndef GL_BGRA_EXT
#define GL_BGRA_EXT 0x80E1
#endif
#ifndef GL_CLAMP_TO_EDGE
#define GL_CLAMP_TO_EDGE 0x812F
#endif
#ifndef WGL_ACCESS_READ_ONLY_NV
#define WGL_ACCESS_READ_ONLY_NV 0x0000
#endif

// WGL_NV_DX_interop2 function signatures (supported by NVIDIA, AMD, and Intel Windows GL drivers)
using PFNWGLDXOPENDEVICENVPROC = HANDLE(WINAPI*)(void* dxDevice);
using PFNWGLDXCLOSEDEVICENVPROC = BOOL(WINAPI*)(HANDLE hDevice);
using PFNWGLDXREGISTEROBJECTNVPROC = HANDLE(WINAPI*)(HANDLE hDevice, void* dxObject,
                                                      GLuint name, GLenum type, GLenum access);
using PFNWGLDXUNREGISTEROBJECTNVPROC = BOOL(WINAPI*)(HANDLE hDevice, HANDLE hObject);
using PFNWGLDXLOCKOBJECTSNVPROC = BOOL(WINAPI*)(HANDLE hDevice, GLint count, HANDLE* hObjects);
using PFNWGLDXUNLOCKOBJECTSNVPROC = BOOL(WINAPI*)(HANDLE hDevice, GLint count, HANDLE* hObjects);
using PFNWGLSWAPINTERVALEXTPROC = BOOL(WINAPI*)(int interval);

struct WglDxInteropApi {
    PFNWGLDXOPENDEVICENVPROC openDevice{nullptr};
    PFNWGLDXCLOSEDEVICENVPROC closeDevice{nullptr};
    PFNWGLDXREGISTEROBJECTNVPROC registerObject{nullptr};
    PFNWGLDXUNREGISTEROBJECTNVPROC unregisterObject{nullptr};
    PFNWGLDXLOCKOBJECTSNVPROC lockObjects{nullptr};
    PFNWGLDXUNLOCKOBJECTSNVPROC unlockObjects{nullptr};
    PFNWGLSWAPINTERVALEXTPROC swapInterval{nullptr};

    bool available() const noexcept {
        return openDevice && closeDevice && registerObject && unregisterObject && lockObjects && unlockObjects;
    }

    void load() noexcept {
        openDevice = reinterpret_cast<PFNWGLDXOPENDEVICENVPROC>(wglGetProcAddress("wglDXOpenDeviceNV"));
        closeDevice = reinterpret_cast<PFNWGLDXCLOSEDEVICENVPROC>(wglGetProcAddress("wglDXCloseDeviceNV"));
        registerObject = reinterpret_cast<PFNWGLDXREGISTEROBJECTNVPROC>(wglGetProcAddress("wglDXRegisterObjectNV"));
        unregisterObject =
            reinterpret_cast<PFNWGLDXUNREGISTEROBJECTNVPROC>(wglGetProcAddress("wglDXUnregisterObjectNV"));
        lockObjects = reinterpret_cast<PFNWGLDXLOCKOBJECTSNVPROC>(wglGetProcAddress("wglDXLockObjectsNV"));
        unlockObjects = reinterpret_cast<PFNWGLDXUNLOCKOBJECTSNVPROC>(wglGetProcAddress("wglDXUnlockObjectsNV"));
        swapInterval = reinterpret_cast<PFNWGLSWAPINTERVALEXTPROC>(wglGetProcAddress("wglSwapIntervalEXT"));
    }
};

class WinOpenGLVideoRenderer final : public VideoRendererBackendImpl {
public:
    ~WinOpenGLVideoRenderer() override { close(); }

    std::string_view backendName() const noexcept override { return "opengl"; }
    bool isZeroCopyActive() const noexcept override { return zeroCopyActive_; }

    Status open(const VideoRendererConfig& config) override {
        close();

        HWND hwnd = reinterpret_cast<HWND>(config.nativeWindow);
        if (!hwnd || !IsWindow(hwnd)) {
            return Status::Error(-1, "OpenGL VideoRenderer requires a valid Win32 HWND");
        }

        hdc_ = GetDC(hwnd);
        if (!hdc_) {
            return Status::Error(-1, "OpenGL GetDC(HWND) failed");
        }

        PIXELFORMATDESCRIPTOR pfd{};
        pfd.nSize = sizeof(pfd);
        pfd.nVersion = 1;
        pfd.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
        pfd.iPixelType = PFD_TYPE_RGBA;
        pfd.cColorBits = 32;
        pfd.cAlphaBits = 8;
        pfd.iLayerType = PFD_MAIN_PLANE;

        const int pf = ChoosePixelFormat(hdc_, &pfd);
        if (pf == 0 || !SetPixelFormat(hdc_, pf, &pfd)) {
            close();
            return Status::Error(-1, "OpenGL SetPixelFormat failed");
        }

        hglrc_ = wglCreateContext(hdc_);
        if (!hglrc_) {
            close();
            return Status::Error(-1, "OpenGL wglCreateContext failed");
        }

        if (!wglMakeCurrent(hdc_, hglrc_)) {
            close();
            return Status::Error(-1, "OpenGL wglMakeCurrent failed");
        }

        interop_.load();
        if (interop_.swapInterval) {
            interop_.swapInterval(config.vsync ? 1 : 0);
        }

        glGenTextures(1, &cpuTexId_);
        glBindTexture(GL_TEXTURE_2D, cpuTexId_);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glBindTexture(GL_TEXTURE_2D, 0);

        // Initialize WGL_NV_DX_interop2 against SharedD3D11Context if supported by the GPU driver
        if (interop_.available()) {
            auto& sharedD3D = SharedD3D11Context::instance();
            if (sharedD3D.ensure().ok() && sharedD3D.device()) {
                d3dDevice_ = sharedD3D.device();
                d3dContext_ = sharedD3D.context();
                dxInteropDev_ = interop_.openDevice(d3dDevice_.Get());
            }
        }

        wglMakeCurrent(nullptr, nullptr);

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

        config_ = config;
        hwnd_ = hwnd;
        vpW_ = vpW;
        vpH_ = vpH;
        zeroCopyActive_ = false;
        return Status::Ok();
    }

    void close() noexcept override {
        if (hdc_ && hglrc_) {
            wglMakeCurrent(hdc_, hglrc_);
            releaseInteropTextureLocked();
            if (dxInteropDev_ && interop_.closeDevice) {
                interop_.closeDevice(dxInteropDev_);
                dxInteropDev_ = nullptr;
            }
            if (cpuTexId_ != 0) {
                glDeleteTextures(1, &cpuTexId_);
                cpuTexId_ = 0;
            }
            wglMakeCurrent(nullptr, nullptr);
        }
        if (hglrc_) {
            wglDeleteContext(hglrc_);
            hglrc_ = nullptr;
        }
        if (hdc_ && hwnd_) {
            ReleaseDC(hwnd_, hdc_);
        }
        hdc_ = nullptr;
        hwnd_ = nullptr;
        processor_.reset();
        d3dContext_.Reset();
        d3dDevice_.Reset();
        cpuBgraScratch_.reset();
        cpuTexW_ = 0;
        cpuTexH_ = 0;
        vpW_ = 0;
        vpH_ = 0;
        zeroCopyActive_ = false;
    }

    Status resize(int32_t width, int32_t height) override {
        if (width <= 0 || height <= 0) {
            return Status::Error(-1, "Invalid OpenGL resize dimensions");
        }
        vpW_ = width;
        vpH_ = height;
        return Status::Ok();
    }

    Status render(const RawVideoFrameView& frame) override {
        if (!hdc_ || !hglrc_) {
            return Status::Error(-1, "OpenGL renderer is not open");
        }

        if (hwnd_ && IsWindow(hwnd_)) {
            RECT rc{};
            if (GetClientRect(hwnd_, &rc)) {
                const int32_t cw = rc.right - rc.left;
                const int32_t ch = rc.bottom - rc.top;
                if (cw > 0 && ch > 0) {
                    vpW_ = cw;
                    vpH_ = ch;
                }
            }
        }

        if (!wglMakeCurrent(hdc_, hglrc_)) {
            return Status::Error(-1, "OpenGL wglMakeCurrent failed in render");
        }

        bool usedZeroCopy = false;
        GLuint texToDraw = 0;

        if (frame.isGpu() && frame.gpu.type == FrameMemoryType::D3D11Texture &&
            dxInteropDev_ && d3dDevice_ && d3dContext_) {
            // Zero-copy D3D11 -> OpenGL path via WGL_NV_DX_interop2
            ComPtr<ID3D11Texture2D> srcTex;
            uint32_t srcSlice = 0;
            if (resolveD3D11TextureOnDevice(frame.gpu, d3dDevice_.Get(), srcTex, srcSlice).ok() &&
                ensureInteropTextureLocked(frame.width, frame.height)) {
                D3D11_TEXTURE2D_DESC srcDesc{};
                srcTex->GetDesc(&srcDesc);

                bool gpuCopied = false;
                if (srcDesc.Format == DXGI_FORMAT_B8G8R8A8_UNORM &&
                    static_cast<int32_t>(srcDesc.Width) == frame.width &&
                    static_cast<int32_t>(srcDesc.Height) == frame.height) {
                    D3D11_BOX box{0, 0, 0, static_cast<UINT>(frame.width), static_cast<UINT>(frame.height), 1};
                    d3dContext_->CopySubresourceRegion(interopTex_.Get(), 0, 0, 0, 0, srcTex.Get(), srcSlice, &box);
                    gpuCopied = true;
                } else {
                    gpuCopied = processor_.process(
                        d3dDevice_.Get(), d3dContext_.Get(),
                        srcTex.Get(), srcSlice, frame.width, frame.height,
                        interopTex_.Get(), frame.width, frame.height).ok();
                }

                if (gpuCopied) {
                    d3dContext_->Flush();
                    if (interop_.lockObjects(dxInteropDev_, 1, &dxInteropObj_)) {
                        texToDraw = interopGlTexId_;
                        usedZeroCopy = true;
                        drawQuad(texToDraw, frame.width, frame.height);
                        interop_.unlockObjects(dxInteropDev_, 1, &dxInteropObj_);
                    }
                }
            }
        }

        if (!usedZeroCopy) {
            // Fallback: CPU frame (or D3D11 readback if WGL_NV_DX_interop2 is unavailable)
            RawVideoFrameView cpuView = frame;
            if (frame.isGpu()) {
                if (auto st = downloadD3D11TextureToCpu(
                        frame.gpu, frame.width, frame.height, PixelFormat::BGRA, cpuBgraScratch_); !st) {
                    wglMakeCurrent(nullptr, nullptr);
                    return st;
                }
                cpuView = cpuBgraScratch_.view();
            } else if (frame.format != PixelFormat::BGRA) {
                if (cpuBgraScratch_.width() != frame.width || cpuBgraScratch_.height() != frame.height ||
                    cpuBgraScratch_.format() != PixelFormat::BGRA) {
                    cpuBgraScratch_.allocate(PixelFormat::BGRA, frame.width, frame.height, frame.pts);
                }
                if (auto st = VideoConverter::convert(frame, cpuBgraScratch_.mutableView()); !st) {
                    wglMakeCurrent(nullptr, nullptr);
                    return st;
                }
                cpuView = cpuBgraScratch_.view();
            }

            glBindTexture(GL_TEXTURE_2D, cpuTexId_);
            glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
            if (cpuTexW_ != frame.width || cpuTexH_ != frame.height) {
                glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, frame.width, frame.height,
                             0, GL_BGRA_EXT, GL_UNSIGNED_BYTE, cpuView.data[0]);
                cpuTexW_ = frame.width;
                cpuTexH_ = frame.height;
            } else {
                glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, frame.width, frame.height,
                                GL_BGRA_EXT, GL_UNSIGNED_BYTE, cpuView.data[0]);
            }
            glBindTexture(GL_TEXTURE_2D, 0);

            drawQuad(cpuTexId_, frame.width, frame.height);
        }

        SwapBuffers(hdc_);
        wglMakeCurrent(nullptr, nullptr);
        zeroCopyActive_ = usedZeroCopy;
        return Status::Ok();
    }

private:
    void releaseInteropTextureLocked() noexcept {
        if (dxInteropDev_ && dxInteropObj_ && interop_.unregisterObject) {
            interop_.unregisterObject(dxInteropDev_, dxInteropObj_);
            dxInteropObj_ = nullptr;
        }
        if (interopGlTexId_ != 0) {
            glDeleteTextures(1, &interopGlTexId_);
            interopGlTexId_ = 0;
        }
        interopTex_.Reset();
        interopW_ = 0;
        interopH_ = 0;
    }

    bool ensureInteropTextureLocked(int32_t w, int32_t h) {
        if (dxInteropObj_ && interopTex_ && interopGlTexId_ != 0 && interopW_ == w && interopH_ == h) {
            return true;
        }
        releaseInteropTextureLocked();

        D3D11_TEXTURE2D_DESC desc{};
        desc.Width = static_cast<UINT>(w);
        desc.Height = static_cast<UINT>(h);
        desc.MipLevels = 1;
        desc.ArraySize = 1;
        desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        desc.SampleDesc.Count = 1;
        desc.Usage = D3D11_USAGE_DEFAULT;
        desc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;

        if (FAILED(d3dDevice_->CreateTexture2D(&desc, nullptr, &interopTex_)) || !interopTex_) {
            return false;
        }

        glGenTextures(1, &interopGlTexId_);
        glBindTexture(GL_TEXTURE_2D, interopGlTexId_);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glBindTexture(GL_TEXTURE_2D, 0);

        dxInteropObj_ = interop_.registerObject(
            dxInteropDev_, interopTex_.Get(), interopGlTexId_, GL_TEXTURE_2D, WGL_ACCESS_READ_ONLY_NV);
        if (!dxInteropObj_) {
            releaseInteropTextureLocked();
            return false;
        }
        interopW_ = w;
        interopH_ = h;
        return true;
    }

    void drawQuad(GLuint texId, int32_t srcW, int32_t srcH) const {
        glViewport(0, 0, vpW_, vpH_);
        glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);

        float xScale = 1.0f;
        float yScale = 1.0f;
        if (srcW > 0 && srcH > 0 && vpW_ > 0 && vpH_ > 0 && config_.scaleMode != RenderScaleMode::Stretch) {
            const float srcAspect = static_cast<float>(srcW) / static_cast<float>(srcH);
            const float vpAspect = static_cast<float>(vpW_) / static_cast<float>(vpH_);
            if (config_.scaleMode == RenderScaleMode::AspectFit) {
                if (srcAspect > vpAspect) {
                    yScale = vpAspect / srcAspect;
                } else {
                    xScale = srcAspect / vpAspect;
                }
            } else if (config_.scaleMode == RenderScaleMode::AspectFill) {
                if (srcAspect > vpAspect) {
                    xScale = srcAspect / vpAspect;
                } else {
                    yScale = vpAspect / srcAspect;
                }
            }
        }

        glMatrixMode(GL_PROJECTION);
        glLoadIdentity();
        glMatrixMode(GL_MODELVIEW);
        glLoadIdentity();

        glEnable(GL_TEXTURE_2D);
        glBindTexture(GL_TEXTURE_2D, texId);
        glColor4f(1.0f, 1.0f, 1.0f, 1.0f);

        // Top-down image: v=0 at top (+yScale), v=1 at bottom (-yScale)
        glBegin(GL_QUADS);
        glTexCoord2f(0.0f, 1.0f); glVertex2f(-xScale, -yScale);
        glTexCoord2f(1.0f, 1.0f); glVertex2f( xScale, -yScale);
        glTexCoord2f(1.0f, 0.0f); glVertex2f( xScale,  yScale);
        glTexCoord2f(0.0f, 0.0f); glVertex2f(-xScale,  yScale);
        glEnd();

        glBindTexture(GL_TEXTURE_2D, 0);
        glDisable(GL_TEXTURE_2D);
    }

    VideoRendererConfig config_{};
    HWND hwnd_{nullptr};
    HDC hdc_{nullptr};
    HGLRC hglrc_{nullptr};
    int32_t vpW_{0};
    int32_t vpH_{0};
    bool zeroCopyActive_{false};

    WglDxInteropApi interop_{};
    ComPtr<ID3D11Device> d3dDevice_{};
    ComPtr<ID3D11DeviceContext> d3dContext_{};
    D3D11VideoProcessor processor_{};
    HANDLE dxInteropDev_{nullptr};
    HANDLE dxInteropObj_{nullptr};
    ComPtr<ID3D11Texture2D> interopTex_{};
    GLuint interopGlTexId_{0};
    int32_t interopW_{0};
    int32_t interopH_{0};

    GLuint cpuTexId_{0};
    int32_t cpuTexW_{0};
    int32_t cpuTexH_{0};
    RawVideoFrame cpuBgraScratch_{};
};

} // namespace

std::unique_ptr<VideoRendererBackendImpl> createWinOpenGLRenderer() {
    return std::make_unique<WinOpenGLVideoRenderer>();
}

} // namespace fluxrtc::detail

#endif // defined(_WIN32)
