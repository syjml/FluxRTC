//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#include <fluxrtc/video_capture.hpp>

#include <fluxrtc/annexb.hpp>
#include <fluxrtc/video_converter.hpp>

#if defined(_WIN32)
#include "WinCameraCapture.hpp"
#include "WinD3D11Context.hpp"
#include "WinScreenCapture.hpp"
#endif

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavcodec/bsf.h>
#include <libavdevice/avdevice.h>
#include <libavformat/avformat.h>
#include <libavutil/dict.h>
#include <libavutil/error.h>
#include <libavutil/imgutils.h>
#include <libavutil/pixfmt.h>
#include <libswscale/swscale.h>
}

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <fstream>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace fluxrtc {

#if defined(__APPLE__)
namespace detail {
std::vector<VideoDeviceInfo> enumerateAppleVideoDevices();
} // namespace detail
#endif

namespace {

void ensureAvDeviceRegistered() {
    static std::once_flag once;
    std::call_once(once, []() { avdevice_register_all(); });
}

struct AVFormatContextDeleter {
    void operator()(AVFormatContext* ctx) const noexcept {
        if (ctx != nullptr) {
            avformat_close_input(&ctx);
        }
    }
};
struct AVCodecContextDeleter {
    void operator()(AVCodecContext* ctx) const noexcept {
        avcodec_free_context(&ctx);
    }
};
struct AVFrameDeleter {
    void operator()(AVFrame* f) const noexcept {
        av_frame_free(&f);
    }
};
struct AVPacketDeleter {
    void operator()(AVPacket* p) const noexcept {
        av_packet_free(&p);
    }
};
struct SwsContextDeleter {
    void operator()(SwsContext* s) const noexcept {
        sws_freeContext(s);
    }
};
struct AVBSFContextDeleter {
    void operator()(AVBSFContext* b) const noexcept {
        av_bsf_free(&b);
    }
};

using FormatCtxPtr = std::unique_ptr<AVFormatContext, AVFormatContextDeleter>;
using CodecCtxPtr  = std::unique_ptr<AVCodecContext, AVCodecContextDeleter>;
using FramePtr     = std::unique_ptr<AVFrame, AVFrameDeleter>;
using PacketPtr    = std::unique_ptr<AVPacket, AVPacketDeleter>;
using SwsPtr       = std::unique_ptr<SwsContext, SwsContextDeleter>;
using BsfCtxPtr    = std::unique_ptr<AVBSFContext, AVBSFContextDeleter>;

std::string ffErrorString(int errnum) {
    char buf[AV_ERROR_MAX_STRING_SIZE]{};
    av_strerror(errnum, buf, sizeof(buf));
    return std::string(buf);
}

std::string lowerExtension(const std::string& path) {
    const size_t dot = path.find_last_of('.');
    if (dot == std::string::npos) return {};
    std::string ext = path.substr(dot + 1);
    for (char& c : ext) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return ext;
}

PixelFormat detectRawFileFormat(const VideoCaptureConfig& cfg) noexcept {
    if (cfg.rawFileFormat != PixelFormat::Unknown) {
        return cfg.rawFileFormat;
    }
    const std::string ext = lowerExtension(cfg.deviceId);
    if (ext == "yuv" || ext == "i420") return PixelFormat::I420;
    if (ext == "yv12")                 return PixelFormat::YV12;
    if (ext == "nv12")                 return PixelFormat::NV12;
    if (ext == "nv21")                 return PixelFormat::NV21;
    if (ext == "yuy2" || ext == "yuyv") return PixelFormat::YUY2;
    if (ext == "rgb" || ext == "rgb24") return PixelFormat::RGB24;
    if (ext == "bgr" || ext == "bgr24") return PixelFormat::BGR24;
    if (ext == "rgba")                 return PixelFormat::RGBA;
    if (ext == "bgra")                 return PixelFormat::BGRA;
    if (ext == "argb")                 return PixelFormat::ARGB;
    return PixelFormat::Unknown;
}

PixelFormat fromAvPixFmt(AVPixelFormat fmt) noexcept {
    switch (fmt) {
        case AV_PIX_FMT_YUV420P:
        case AV_PIX_FMT_YUVJ420P:
            return PixelFormat::I420;
        case AV_PIX_FMT_NV12:
            return PixelFormat::NV12;
        case AV_PIX_FMT_NV21:
            return PixelFormat::NV21;
        case AV_PIX_FMT_YUYV422:
            return PixelFormat::YUY2;
        case AV_PIX_FMT_RGB24:
            return PixelFormat::RGB24;
        case AV_PIX_FMT_BGR24:
            return PixelFormat::BGR24;
        case AV_PIX_FMT_RGBA:
            return PixelFormat::RGBA;
        case AV_PIX_FMT_BGRA:
            return PixelFormat::BGRA;
        case AV_PIX_FMT_ARGB:
            return PixelFormat::ARGB;
        default:
            return PixelFormat::Unknown;
    }
}

void appendNalu4(std::vector<uint8_t>& out, std::span<const uint8_t> payload) {
    if (payload.empty()) return;
    static constexpr uint8_t kStart[4] = {0, 0, 0, 1};
    out.insert(out.end(), kStart, kStart + 4);
    out.insert(out.end(), payload.begin(), payload.end());
}

bool isKeyframeByNalu(std::span<const uint8_t> annexB, VideoCodec codec) {
    for (const auto& n : AnnexBScanner(annexB)) {
        if (n.isKeyframe(codec)) {
            return true;
        }
    }
    return false;
}

bool hasParameterSets(std::span<const uint8_t> annexB, VideoCodec codec) {
    return extractParameterSets(codec, annexB).ready(codec);
}

void fillSyntheticPatternI420(RawVideoFrame& frame, int64_t frameIndex) {
    auto v = frame.mutableView();
    const int32_t w = v.width;
    const int32_t h = v.height;
    const int32_t shift = static_cast<int32_t>((frameIndex * 6) % std::max(1, w));

    // Animated 4-bar color pattern (White, Yellow, Cyan, Green) in YUV 4:2:0
    static constexpr uint8_t kBarY[4] = {235, 210, 170, 145};
    static constexpr uint8_t kBarU[4] = {128, 16,  166, 54};
    static constexpr uint8_t kBarV[4] = {128, 146, 16,  34};

    for (int32_t y = 0; y < h; ++y) {
        uint8_t* row = v.data[0] + static_cast<size_t>(y) * static_cast<size_t>(v.stride[0]);
        for (int32_t x = 0; x < w; ++x) {
            const int32_t bar = (((x + shift) * 4) / w) & 3;
            row[x] = kBarY[bar];
        }
    }
    const int32_t cw = (w + 1) / 2;
    const int32_t ch = (h + 1) / 2;
    for (int32_t y = 0; y < ch; ++y) {
        uint8_t* uRow = v.data[1] + static_cast<size_t>(y) * static_cast<size_t>(v.stride[1]);
        uint8_t* vRow = v.data[2] + static_cast<size_t>(y) * static_cast<size_t>(v.stride[2]);
        for (int32_t x = 0; x < cw; ++x) {
            const int32_t bar = ((((x * 2) + shift) * 4) / w) & 3;
            uRow[x] = kBarU[bar];
            vRow[x] = kBarV[bar];
        }
    }
}

void resolvePlatformVideoInput(const VideoCaptureConfig& cfg,
                               std::string& outFormatName,
                               std::string& outInputUrl) {
    outFormatName = cfg.inputFormatOverride;
    if (cfg.sourceType == VideoSourceType::FileOrUrl) {
        outInputUrl = cfg.deviceId;
        return;
    }

#if defined(__APPLE__)
    if (outFormatName.empty()) {
        outFormatName = "avfoundation";
    }
    if (cfg.sourceType == VideoSourceType::Screen) {
        const int32_t idx = cfg.screenIndex >= 0 ? cfg.screenIndex : 0;
        outInputUrl = (cfg.deviceId.empty() ? ("Capture screen " + std::to_string(idx)) : cfg.deviceId) + ":none";
    } else {
        outInputUrl = (cfg.deviceId.empty() ? "default" : cfg.deviceId) + ":none";
    }
#elif defined(_WIN32)
    if (cfg.sourceType == VideoSourceType::Screen) {
        if (outFormatName.empty()) outFormatName = "gdigrab";
        outInputUrl = cfg.deviceId.empty() ? "desktop" : cfg.deviceId;
    } else {
        if (outFormatName.empty()) outFormatName = "dshow";
        outInputUrl = cfg.deviceId.empty() ? "video=default" : ("video=" + cfg.deviceId);
    }
#else
    if (cfg.sourceType == VideoSourceType::Screen) {
        if (outFormatName.empty()) outFormatName = "x11grab";
        outInputUrl = cfg.deviceId.empty() ? ":0.0" : cfg.deviceId;
    } else {
        if (outFormatName.empty()) outFormatName = "v4l2";
        outInputUrl = cfg.deviceId.empty() ? "/dev/video0" : cfg.deviceId;
    }
#endif
}

} // namespace

// ===========================================================================
// VideoCapture::Impl
// ===========================================================================
struct VideoCapture::Impl {
    VideoCaptureConfig config{};
    bool opened{false};
    std::string backendName{};
    CaptureDataType resolvedType{CaptureDataType::RawFrame};
    VideoCodec encodedCodec{VideoCodec::H264};

    // FFmpeg state (demux/decode/passthrough)
    FormatCtxPtr fmtCtx{};
    CodecCtxPtr decCtx{};
    BsfCtxPtr bsfCtx{};
    FramePtr avFrame{};
    PacketPtr avPacket{};
    PacketPtr bsfPacket{};
    SwsPtr sws{};
    int videoStreamIndex{-1};
    int32_t swsSrcW{0};
    int32_t swsSrcH{0};
    AVPixelFormat swsSrcFmt{AV_PIX_FMT_NONE};
    std::vector<uint8_t> cachedParamSets{};

    // Unframed raw pixel file reader state (.yuv / .nv12 / .rgba / .bgra ...)
    std::ifstream rawFile{};
    PixelFormat rawFileFmt{PixelFormat::Unknown};
    int32_t rawFileW{0};
    int32_t rawFileH{0};
    size_t rawFileFrameBytes{0};
    std::vector<uint8_t> rawFileBuf{};

    // Output staging frames
    RawVideoFrame workFrame{};
    RawVideoFrame convertedFrame{};
    RawVideoFrame rotatedFrame{};

#if defined(_WIN32)
    // Native Windows backends (Screen: WGC/DXGI/GDI; Camera: Media Foundation zero-copy)
    std::unique_ptr<detail::WinScreenCapturer> winScreen{};
    std::unique_ptr<detail::WinMfCameraCapturer> winMfCamera{};
    detail::D3D11VideoProcessor gpuProcessor{};
    struct GpuOutSlot {
        Microsoft::WRL::ComPtr<ID3D11Texture2D> tex{};
        HANDLE sharedHandle{nullptr};
    };
    std::array<GpuOutSlot, 3> gpuOutPool_{};
    int32_t gpuOutW_{0};
    int32_t gpuOutH_{0};
    DXGI_FORMAT gpuOutFmt_{DXGI_FORMAT_UNKNOWN};
    size_t gpuOutIdx_{0};
#endif

    // Capture thread lifecycle
    std::atomic<bool> running{false};
    std::mutex sleepMutex{};
    std::condition_variable sleepCv{};
    std::thread worker{};
    FrameCallback frameCallback{};
    PacketCallback packetCallback{};
    DataCallback dataCallback{};

    void stopThread() noexcept {
        running.store(false, std::memory_order_release);
#if defined(_WIN32)
        if (winScreen) {
            winScreen->stop();
        }
        if (winMfCamera) {
            winMfCamera->stop();
        }
#endif
        sleepCv.notify_all();
        if (worker.joinable()) {
            worker.join();
        }
        frameCallback = nullptr;
        packetCallback = nullptr;
        dataCallback = nullptr;
    }

    void closeAll() noexcept {
        stopThread();
#if defined(_WIN32)
        if (winScreen) {
            winScreen->close();
            winScreen.reset();
        }
        if (winMfCamera) {
            winMfCamera->close();
            winMfCamera.reset();
        }
        gpuProcessor.reset();
        for (auto& slot : gpuOutPool_) {
            slot.tex.Reset();
            slot.sharedHandle = nullptr;
        }
        gpuOutW_ = 0;
        gpuOutH_ = 0;
        gpuOutFmt_ = DXGI_FORMAT_UNKNOWN;
#endif
        if (rawFile.is_open()) {
            rawFile.close();
        }
        rawFileFmt = PixelFormat::Unknown;
        rawFileW = 0;
        rawFileH = 0;
        rawFileFrameBytes = 0;
        rawFileBuf.clear();

        bsfCtx.reset();
        bsfPacket.reset();
        fmtCtx.reset();
        decCtx.reset();
        avFrame.reset();
        avPacket.reset();
        sws.reset();
        videoStreamIndex = -1;
        swsSrcW = 0;
        swsSrcH = 0;
        swsSrcFmt = AV_PIX_FMT_NONE;
        cachedParamSets.clear();
        workFrame.reset();
        convertedFrame.reset();
        rotatedFrame.reset();
        backendName.clear();
        resolvedType = CaptureDataType::RawFrame;
        encodedCodec = VideoCodec::H264;
        opened = false;
    }

    Status ensureDecoderForFmtCtx() {
        if (decCtx && avFrame) {
            return Status::Ok();
        }
        if (!fmtCtx || videoStreamIndex < 0) {
            return Status::Error(-1, "No active FFmpeg format context for decoder initialization");
        }
        const AVCodecParameters* par = fmtCtx->streams[videoStreamIndex]->codecpar;
        const AVCodec* decoder = avcodec_find_decoder(par->codec_id);
        if (!decoder) {
            return Status::Error(-1, "No FFmpeg decoder found for input video stream");
        }
        CodecCtxPtr dc(avcodec_alloc_context3(decoder));
        if (!dc) {
            return Status::Error(-1, "Failed to allocate video capture decoder context");
        }
        if (const int cpRet = avcodec_parameters_to_context(dc.get(), par); cpRet < 0) {
            return Status::Error(cpRet, "avcodec_parameters_to_context failed: " + ffErrorString(cpRet));
        }
        dc->thread_count = 1;
        if (const int decRet = avcodec_open2(dc.get(), decoder, nullptr); decRet < 0) {
            return Status::Error(decRet, "avcodec_open2(capture) failed: " + ffErrorString(decRet));
        }
        FramePtr f(av_frame_alloc());
        if (!f) {
            return Status::Error(-1, "Failed to allocate capture AVFrame");
        }
        decCtx = std::move(dc);
        avFrame = std::move(f);
        return Status::Ok();
    }

    Status initAnnexBBsf() {
        bsfCtx.reset();
        if (!fmtCtx || videoStreamIndex < 0) {
            return Status::Error(-1, "Missing format context for Annex-B bitstream filter");
        }
        const AVCodecParameters* par = fmtCtx->streams[videoStreamIndex]->codecpar;
        const char* bsfName = nullptr;
        if (par->codec_id == AV_CODEC_ID_H264) {
            encodedCodec = VideoCodec::H264;
            if (par->extradata_size >= 7 && par->extradata && par->extradata[0] == 1) {
                bsfName = "h264_mp4toannexb";
            }
        } else if (par->codec_id == AV_CODEC_ID_HEVC) {
            encodedCodec = VideoCodec::H265;
            if (par->extradata_size >= 23 && par->extradata && par->extradata[0] == 1) {
                bsfName = "hevc_mp4toannexb";
            }
        } else {
            return Status::Error(-1, "Compressed passthrough only supports H.264 and H.265 streams");
        }

        if (bsfName) {
            const AVBitStreamFilter* bsf = av_bsf_get_by_name(bsfName);
            if (!bsf) {
                return Status::Error(-1, std::string("FFmpeg bitstream filter not found: ") + bsfName);
            }
            AVBSFContext* rawBsf = nullptr;
            if (const int r = av_bsf_alloc(bsf, &rawBsf); r < 0 || !rawBsf) {
                return Status::Error(r, "av_bsf_alloc failed: " + ffErrorString(r));
            }
            BsfCtxPtr holder(rawBsf);
            if (const int r = avcodec_parameters_copy(holder->par_in, par); r < 0) {
                return Status::Error(r, "avcodec_parameters_copy(bsf) failed: " + ffErrorString(r));
            }
            holder->time_base_in = fmtCtx->streams[videoStreamIndex]->time_base;
            if (const int r = av_bsf_init(holder.get()); r < 0) {
                return Status::Error(r, "av_bsf_init failed: " + ffErrorString(r));
            }
            bsfCtx = std::move(holder);
        }

        if (!bsfPacket) {
            bsfPacket.reset(av_packet_alloc());
        }
        return Status::Ok();
    }

    void deliverRawFrame(const RawVideoFrameView& view) {
        if (frameCallback) {
            frameCallback(view);
        }
        if (dataCallback) {
            CapturedVideoData item{};
            item.type = CaptureDataType::RawFrame;
            item.rawFrame = view;
            dataCallback(item);
        }
    }

    void deliverCompressedPacket(const EncodedVideoPacket& pkt) {
        if (packetCallback) {
            packetCallback(pkt);
        }
        if (dataCallback) {
            CapturedVideoData item{};
            item.type = CaptureDataType::Compressed;
            item.packet = &pkt;
            dataCallback(item);
        }
    }

    void emitTransformed(const RawVideoFrameView& rawSrc, int64_t ptsUs) {
#if defined(_WIN32)
        // Zero-copy GPU path: keep texture in VRAM and convert/scale via ID3D11VideoProcessor
        if (rawSrc.isGpu() && rawSrc.gpu.type == FrameMemoryType::D3D11Texture) {
            const bool swaps = (config.rotation == Rotation::Rotate90 ||
                                config.rotation == Rotation::Rotate270);
            const int32_t outW = swaps ? config.height : config.width;
            const int32_t outH = swaps ? config.width : config.height;
            const bool wantBgra = (config.outputFormat == PixelFormat::BGRA ||
                                   config.outputFormat == PixelFormat::RGBA ||
                                   config.outputFormat == PixelFormat::ARGB);
            const PixelFormat dstGpuFluxFmt = wantBgra ? PixelFormat::BGRA : PixelFormat::NV12;
            const DXGI_FORMAT dstDxgiFmt = wantBgra ? DXGI_FORMAT_B8G8R8A8_UNORM : DXGI_FORMAT_NV12;

            if (config.rotation == Rotation::None &&
                rawSrc.width == outW && rawSrc.height == outH &&
                rawSrc.gpu.nativeFormat == dstGpuFluxFmt) {
                deliverRawFrame(rawSrc);
                return;
            }

            const int32_t alignedW = (dstDxgiFmt == DXGI_FORMAT_NV12) ? std::max(2, outW & ~1) : outW;
            const int32_t alignedH = (dstDxgiFmt == DXGI_FORMAT_NV12) ? std::max(2, outH & ~1) : outH;

            auto& sharedD3D = detail::SharedD3D11Context::instance();
            if (sharedD3D.ensure().ok() && sharedD3D.device() && sharedD3D.context()) {
                Microsoft::WRL::ComPtr<ID3D11Texture2D> srcTex;
                uint32_t srcSlice = 0;
                if (detail::resolveD3D11TextureOnDevice(rawSrc.gpu, sharedD3D.device(), srcTex, srcSlice).ok()) {
                    bool poolReady = (gpuOutPool_[0].tex != nullptr &&
                                      gpuOutW_ == alignedW && gpuOutH_ == alignedH &&
                                      gpuOutFmt_ == dstDxgiFmt);
                    if (!poolReady) {
                        for (auto& slot : gpuOutPool_) {
                            slot.tex.Reset();
                            slot.sharedHandle = nullptr;
                        }
                        D3D11_TEXTURE2D_DESC desc{};
                        desc.Width = static_cast<UINT>(alignedW);
                        desc.Height = static_cast<UINT>(alignedH);
                        desc.MipLevels = 1;
                        desc.ArraySize = 1;
                        desc.Format = dstDxgiFmt;
                        desc.SampleDesc.Count = 1;
                        desc.Usage = D3D11_USAGE_DEFAULT;
                        desc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
                        desc.MiscFlags = D3D11_RESOURCE_MISC_SHARED;

                        poolReady = true;
                        for (auto& slot : gpuOutPool_) {
                            HRESULT hr = sharedD3D.device()->CreateTexture2D(&desc, nullptr, &slot.tex);
                            if (FAILED(hr) || !slot.tex) {
                                desc.MiscFlags = 0;
                                hr = sharedD3D.device()->CreateTexture2D(&desc, nullptr, &slot.tex);
                                if (FAILED(hr) || !slot.tex) {
                                    poolReady = false;
                                    break;
                                }
                            }
                            Microsoft::WRL::ComPtr<IDXGIResource> dxgiRes;
                            if (SUCCEEDED(slot.tex.As(&dxgiRes)) && dxgiRes) {
                                dxgiRes->GetSharedHandle(&slot.sharedHandle);
                            }
                        }
                        if (poolReady) {
                            gpuOutW_ = alignedW;
                            gpuOutH_ = alignedH;
                            gpuOutFmt_ = dstDxgiFmt;
                            gpuOutIdx_ = 0;
                        }
                    }

                    if (poolReady) {
                        auto& slot = gpuOutPool_[gpuOutIdx_];
                        gpuOutIdx_ = (gpuOutIdx_ + 1) % gpuOutPool_.size();
                        if (gpuProcessor.process(sharedD3D.device(), sharedD3D.context(),
                                                 srcTex.Get(), srcSlice, rawSrc.width, rawSrc.height,
                                                 slot.tex.Get(), alignedW, alignedH,
                                                 nullptr, nullptr, config.rotation).ok()) {
                            auto gpuHandle = detail::makeD3D11GpuHandle(
                                sharedD3D.device(), slot.tex.Get(), 0, dstGpuFluxFmt, slot.sharedHandle);
                            const auto outView = RawVideoFrameView::fromGpu(
                                std::move(gpuHandle), alignedW, alignedH, ptsUs);
                            deliverRawFrame(outView);
                            return;
                        }
                    }
                }
            }

            // Fallback when ID3D11VideoProcessor is unavailable (e.g. WARP software adapter on headless CI):
            // download GPU texture to CPU so requested output dimensions/format contract is still honored.
            RawVideoFrame cpuFallback;
            if (detail::downloadD3D11TextureToCpu(rawSrc.gpu, rawSrc.width, rawSrc.height,
                                                  PixelFormat::BGRA, cpuFallback).ok()) {
                cpuFallback.setPts(ptsUs);
                emitTransformed(cpuFallback.view(), ptsUs);
                return;
            }
            deliverRawFrame(rawSrc);
            return;
        }
#endif
        const bool swaps = (config.rotation == Rotation::Rotate90 ||
                            config.rotation == Rotation::Rotate270);
        const int32_t rotW = swaps ? config.height : config.width;
        const int32_t rotH = swaps ? config.width : config.height;

        if (convertedFrame.width() != config.width ||
            convertedFrame.height() != config.height ||
            convertedFrame.format() != config.outputFormat) {
            convertedFrame.allocate(config.outputFormat, config.width, config.height, ptsUs);
        }
        convertedFrame.setPts(ptsUs);

        if (!VideoConverter::convertAndScale(rawSrc, convertedFrame.mutableView()).ok()) {
            return;
        }

        if (config.rotation == Rotation::None) {
            deliverRawFrame(convertedFrame.view());
            return;
        }

        if (rotatedFrame.width() != rotW ||
            rotatedFrame.height() != rotH ||
            rotatedFrame.format() != config.outputFormat) {
            rotatedFrame.allocate(config.outputFormat, rotW, rotH, ptsUs);
        }
        rotatedFrame.setPts(ptsUs);

        if (VideoConverter::rotate(convertedFrame.view(), rotatedFrame.mutableView(), config.rotation).ok()) {
            deliverRawFrame(rotatedFrame.view());
        }
    }

    void emitAvFrame(const AVFrame* avf, int64_t ptsUs) {
        const int32_t w = avf->width;
        const int32_t h = avf->height;
        const PixelFormat fluxFmt = fromAvPixFmt(static_cast<AVPixelFormat>(avf->format));

        if (fluxFmt != PixelFormat::Unknown) {
            RawVideoFrameView view{};
            if (fluxFmt == PixelFormat::I420) {
                view = RawVideoFrameView::fromI420(avf->data[0], avf->linesize[0],
                                                   avf->data[1], avf->linesize[1],
                                                   avf->data[2], avf->linesize[2],
                                                   w, h, ptsUs);
            } else if (fluxFmt == PixelFormat::NV12) {
                view = RawVideoFrameView::fromNV12(avf->data[0], avf->linesize[0],
                                                   avf->data[1], avf->linesize[1],
                                                   w, h, ptsUs);
            } else if (fluxFmt == PixelFormat::NV21) {
                view = RawVideoFrameView::fromNV21(avf->data[0], avf->linesize[0],
                                                   avf->data[1], avf->linesize[1],
                                                   w, h, ptsUs);
            } else {
                view = RawVideoFrameView::fromPacked(fluxFmt, avf->data[0], avf->linesize[0],
                                                     w, h, ptsUs);
            }
            emitTransformed(view, ptsUs);
            return;
        }

        if (!sws || swsSrcW != w || swsSrcH != h || swsSrcFmt != static_cast<AVPixelFormat>(avf->format)) {
            sws.reset(sws_getContext(w, h, static_cast<AVPixelFormat>(avf->format),
                                     w, h, AV_PIX_FMT_YUV420P,
                                     SWS_BILINEAR, nullptr, nullptr, nullptr));
            swsSrcW = w;
            swsSrcH = h;
            swsSrcFmt = static_cast<AVPixelFormat>(avf->format);
        }
        if (!sws) {
            return;
        }
        if (workFrame.width() != w || workFrame.height() != h || workFrame.format() != PixelFormat::I420) {
            workFrame.allocate(PixelFormat::I420, w, h, ptsUs);
        }
        auto mv = workFrame.mutableView();
        sws_scale(sws.get(), avf->data, avf->linesize, 0, h, mv.data.data(), mv.stride.data());
        workFrame.setPts(ptsUs);
        emitTransformed(workFrame.view(), ptsUs);
    }

    void waitUntil(std::chrono::steady_clock::time_point target) {
        std::unique_lock<std::mutex> lock(sleepMutex);
        sleepCv.wait_until(lock, target, [this]() {
            return !running.load(std::memory_order_acquire);
        });
    }

    void runSyntheticLoop() {
        workFrame.allocate(PixelFormat::I420, config.width, config.height, 0);
        const auto framePeriod = std::chrono::microseconds(1'000'000 / std::max(1, config.fps));
        auto nextTick = std::chrono::steady_clock::now();
        int64_t frameIndex = 0;

        while (running.load(std::memory_order_acquire)) {
            const int64_t ptsUs = frameIndex * framePeriod.count();
            fillSyntheticPatternI420(workFrame, frameIndex);
            workFrame.setPts(ptsUs);
            emitTransformed(workFrame.view(), ptsUs);

            ++frameIndex;
            nextTick += framePeriod;
            waitUntil(nextTick);
        }
    }

    void runRawFileLoop() {
        const auto framePeriod = std::chrono::microseconds(1'000'000 / std::max(1, config.fps));
        auto nextTick = std::chrono::steady_clock::now();
        int64_t frameIndex = 0;

        rawFile.clear();
        rawFile.seekg(0, std::ios::beg);

        while (running.load(std::memory_order_acquire)) {
            rawFile.read(reinterpret_cast<char*>(rawFileBuf.data()),
                         static_cast<std::streamsize>(rawFileFrameBytes));
            if (static_cast<size_t>(rawFile.gcount()) < rawFileFrameBytes) {
                if (config.loopFile) {
                    rawFile.clear();
                    rawFile.seekg(0, std::ios::beg);
                    rawFile.read(reinterpret_cast<char*>(rawFileBuf.data()),
                                 static_cast<std::streamsize>(rawFileFrameBytes));
                    if (static_cast<size_t>(rawFile.gcount()) < rawFileFrameBytes) {
                        break;
                    }
                } else {
                    break;
                }
            }

            const int64_t ptsUs = frameIndex * framePeriod.count();
            const auto view = RawVideoFrameView::fromContiguous(
                rawFileFmt, rawFileBuf.data(), rawFileW, rawFileH, ptsUs);
            if (view.isValid()) {
                emitTransformed(view, ptsUs);
                ++frameIndex;
            }

            nextTick += framePeriod;
            waitUntil(nextTick);
        }
    }

    void emitAnnexBPacket(const uint8_t* data, size_t size, int64_t ptsUs, bool flaggedKey) {
        if (!data || size == 0) return;
        std::vector<uint8_t> annexB = normalizeAnnexB4({data, size});
        if (annexB.empty()) {
            annexB.assign(data, data + size);
        }

        const auto ps = extractParameterSets(encodedCodec, annexB);
        if (ps.ready(encodedCodec)) {
            cachedParamSets.clear();
            if (encodedCodec == VideoCodec::H265 && !ps.vps.empty()) {
                appendNalu4(cachedParamSets, ps.vps);
            }
            appendNalu4(cachedParamSets, ps.sps);
            appendNalu4(cachedParamSets, ps.pps);
        }

        const bool isKey = flaggedKey || isKeyframeByNalu(annexB, encodedCodec);
        if (isKey && !cachedParamSets.empty() && !hasParameterSets(annexB, encodedCodec)) {
            std::vector<uint8_t> prefixed;
            prefixed.reserve(cachedParamSets.size() + annexB.size());
            prefixed.insert(prefixed.end(), cachedParamSets.begin(), cachedParamSets.end());
            prefixed.insert(prefixed.end(), annexB.begin(), annexB.end());
            annexB = std::move(prefixed);
        }

        EncodedVideoPacket out{};
        out.data = std::move(annexB);
        out.pts = ptsUs;
        out.dts = ptsUs;
        out.isKeyframe = isKey;
        out.codec = encodedCodec;
        deliverCompressedPacket(out);
    }

    void runCompressedDemuxLoop() {
        const auto framePeriod = std::chrono::microseconds(1'000'000 / std::max(1, config.fps));
        auto nextTick = std::chrono::steady_clock::now();
        int64_t frameIndex = 0;

        while (running.load(std::memory_order_acquire)) {
            const int readRet = av_read_frame(fmtCtx.get(), avPacket.get());
            if (readRet < 0) {
                if (config.loopFile && readRet == AVERROR_EOF) {
                    av_seek_frame(fmtCtx.get(), videoStreamIndex, 0, AVSEEK_FLAG_BACKWARD);
                    if (bsfCtx) {
                        av_bsf_flush(bsfCtx.get());
                    }
                    continue;
                }
                if (readRet == AVERROR(EAGAIN)) {
                    waitUntil(std::chrono::steady_clock::now() + std::chrono::milliseconds(2));
                    continue;
                }
                break;
            }

            if (avPacket->stream_index != videoStreamIndex) {
                av_packet_unref(avPacket.get());
                continue;
            }

            const bool flaggedKey = (avPacket->flags & AV_PKT_FLAG_KEY) != 0;

            if (bsfCtx) {
                const int sendRet = av_bsf_send_packet(bsfCtx.get(), avPacket.get());
                av_packet_unref(avPacket.get());
                if (sendRet < 0) {
                    continue;
                }
                while (running.load(std::memory_order_acquire)) {
                    const int recRet = av_bsf_receive_packet(bsfCtx.get(), bsfPacket.get());
                    if (recRet == AVERROR(EAGAIN) || recRet == AVERROR_EOF) {
                        break;
                    }
                    if (recRet < 0) {
                        break;
                    }
                    const int64_t ptsUs = frameIndex * framePeriod.count();
                    emitAnnexBPacket(bsfPacket->data, static_cast<size_t>(bsfPacket->size),
                                     ptsUs, flaggedKey || ((bsfPacket->flags & AV_PKT_FLAG_KEY) != 0));
                    av_packet_unref(bsfPacket.get());
                    ++frameIndex;

                    nextTick += framePeriod;
                    waitUntil(nextTick);
                }
            } else {
                const int64_t ptsUs = frameIndex * framePeriod.count();
                emitAnnexBPacket(avPacket->data, static_cast<size_t>(avPacket->size), ptsUs, flaggedKey);
                av_packet_unref(avPacket.get());
                ++frameIndex;

                nextTick += framePeriod;
                waitUntil(nextTick);
            }
        }
    }

    void runAvFormatLoop() {
        const bool paceFile = (config.sourceType == VideoSourceType::FileOrUrl);
        const auto framePeriod = std::chrono::microseconds(1'000'000 / std::max(1, config.fps));
        auto nextTick = std::chrono::steady_clock::now();
        int64_t frameIndex = 0;

        while (running.load(std::memory_order_acquire)) {
            const int readRet = av_read_frame(fmtCtx.get(), avPacket.get());
            if (readRet < 0) {
                if (paceFile && config.loopFile && readRet == AVERROR_EOF) {
                    av_seek_frame(fmtCtx.get(), videoStreamIndex, 0, AVSEEK_FLAG_BACKWARD);
                    avcodec_flush_buffers(decCtx.get());
                    continue;
                }
                if (readRet == AVERROR(EAGAIN)) {
                    waitUntil(std::chrono::steady_clock::now() + std::chrono::milliseconds(2));
                    continue;
                }
                break;
            }

            if (avPacket->stream_index != videoStreamIndex) {
                av_packet_unref(avPacket.get());
                continue;
            }

            const int sendRet = avcodec_send_packet(decCtx.get(), avPacket.get());
            av_packet_unref(avPacket.get());
            if (sendRet < 0 && sendRet != AVERROR(EAGAIN)) {
                continue;
            }

            while (running.load(std::memory_order_acquire)) {
                const int recRet = avcodec_receive_frame(decCtx.get(), avFrame.get());
                if (recRet == AVERROR(EAGAIN) || recRet == AVERROR_EOF) {
                    break;
                }
                if (recRet < 0) {
                    break;
                }

                const int64_t ptsUs = frameIndex * framePeriod.count();
                emitAvFrame(avFrame.get(), ptsUs);
                av_frame_unref(avFrame.get());
                ++frameIndex;

                if (paceFile) {
                    nextTick += framePeriod;
                    waitUntil(nextTick);
                }
            }
        }
    }
};

VideoCapture::VideoCapture() : impl_(std::make_unique<Impl>()) {}
VideoCapture::~VideoCapture() {
    close();
}
VideoCapture::VideoCapture(VideoCapture&&) noexcept = default;
VideoCapture& VideoCapture::operator=(VideoCapture&&) noexcept = default;

std::vector<VideoDeviceInfo> VideoCapture::enumerateDevices() {
    ensureAvDeviceRegistered();
#if defined(__APPLE__)
    return detail::enumerateAppleVideoDevices();
#elif defined(_WIN32)
    // Prefer Media Foundation for accurate camera enumeration (avoids mixing audio devices from dshow)
    std::vector<VideoDeviceInfo> result = detail::enumerateWinMfCameraDevices();
    if (result.empty()) {
        const AVInputFormat* ifmt = av_find_input_format("dshow");
        if (ifmt != nullptr) {
            AVDeviceInfoList* devList = nullptr;
            if (avdevice_list_input_sources(ifmt, nullptr, nullptr, &devList) >= 0 && devList != nullptr) {
                for (int i = 0; i < devList->nb_devices; ++i) {
                    const AVDeviceInfo* d = devList->devices[i];
                    if (d == nullptr) continue;
                    VideoDeviceInfo info{};
                    info.id = d->device_name ? d->device_name : "";
                    info.name = d->device_description ? d->device_description : info.id;
                    info.sourceType = VideoSourceType::Camera;
                    info.isDefault = (i == devList->default_device);
                    result.push_back(std::move(info));
                }
                avdevice_free_list_devices(&devList);
            }
        }
    }
    auto screens = detail::enumerateWinScreenDevices();
    result.insert(result.end(),
                  std::make_move_iterator(screens.begin()),
                  std::make_move_iterator(screens.end()));
    return result;
#else
    std::vector<VideoDeviceInfo> result;
    const AVInputFormat* ifmt = av_find_input_format("v4l2");
    if (ifmt != nullptr) {
        AVDeviceInfoList* devList = nullptr;
        if (avdevice_list_input_sources(ifmt, nullptr, nullptr, &devList) >= 0 && devList != nullptr) {
            for (int i = 0; i < devList->nb_devices; ++i) {
                const AVDeviceInfo* d = devList->devices[i];
                if (d == nullptr) continue;
                VideoDeviceInfo info{};
                info.id = d->device_name ? d->device_name : "";
                info.name = d->device_description ? d->device_description : info.id;
                info.sourceType = VideoSourceType::Camera;
                info.isDefault = (i == devList->default_device);
                result.push_back(std::move(info));
            }
            avdevice_free_list_devices(&devList);
        }
    }
    return result;
#endif
}

Status VideoCapture::open(const VideoCaptureConfig& config) {
    close();

    if (config.width <= 0 || config.height <= 0 || config.fps <= 0) {
        return Status::Error(-1, "VideoCapture requires positive width, height, and fps");
    }
    if (config.outputFormat == PixelFormat::Unknown) {
        return Status::Error(-1, "VideoCapture requires a valid outputFormat");
    }
    if (config.sourceType == VideoSourceType::Screen && config.screenIndex < 0) {
        return Status::Error(-1, "VideoCapture screenIndex must be non-negative");
    }
    if (config.sourceType != VideoSourceType::FileOrUrl &&
        config.dataType == CaptureDataType::Compressed) {
        return Status::Error(-1, "CaptureDataType::Compressed is only supported for FileOrUrl sources");
    }

    // 1. Built-in synthetic pattern
    if (config.sourceType == VideoSourceType::Synthetic) {
        impl_->config = config;
        impl_->backendName = "synthetic";
        impl_->resolvedType = CaptureDataType::RawFrame;
        impl_->opened = true;
        return Status::Ok();
    }

    // 2. Native Windows Screen capture (WGC/DXGI zero-copy GPU; GDI CPU)
    if (config.sourceType == VideoSourceType::Screen && config.inputFormatOverride.empty()) {
#if defined(_WIN32)
        std::unique_ptr<detail::WinScreenCapturer> winScreen;
        if (auto st = detail::openWinScreenCapturer(config, winScreen); !st) {
            return st;
        }
        impl_->winScreen = std::move(winScreen);
        impl_->config = config;
        impl_->backendName = std::string(impl_->winScreen->backendName());
        impl_->resolvedType = CaptureDataType::RawFrame;
        impl_->opened = true;
        return Status::Ok();
#else
        if (config.screenBackend != ScreenCaptureBackend::Default) {
            return Status::Error(-1, "ScreenCaptureBackend::WGC/DXGI/GDI are only supported on Windows");
        }
#endif
    }

    // 3. Native Windows Camera capture: Media Foundation (DXGI zero-copy when supported) -> fallback dshow
#if defined(_WIN32)
    if (config.sourceType == VideoSourceType::Camera && config.inputFormatOverride.empty()) {
        auto mfCam = std::make_unique<detail::WinMfCameraCapturer>();
        if (mfCam->open(config).ok()) {
            impl_->backendName = std::string(mfCam->backendName());
            impl_->winMfCamera = std::move(mfCam);
            impl_->config = config;
            impl_->resolvedType = CaptureDataType::RawFrame;
            impl_->opened = true;
            return Status::Ok();
        }
        // Fallback smoothly to FFmpeg DirectShow below
    }
#endif

    // 4. Local file or URL source: distinguish unframed raw pixel files vs compressed media containers
    if (config.sourceType == VideoSourceType::FileOrUrl) {
        if (config.deviceId.empty()) {
            return Status::Error(-1, "VideoCapture FileOrUrl requires a non-empty deviceId/path");
        }

        const PixelFormat rawFmt = detectRawFileFormat(config);
        if (rawFmt != PixelFormat::Unknown && config.inputFormatOverride.empty()) {
            if (config.dataType == CaptureDataType::Compressed) {
                return Status::Error(-1, "Raw pixel file cannot be opened as CaptureDataType::Compressed");
            }
            const int32_t rw = config.rawFileWidth > 0 ? config.rawFileWidth : config.width;
            const int32_t rh = config.rawFileHeight > 0 ? config.rawFileHeight : config.height;
            const size_t frameBytes = requiredFrameBytes(rawFmt, rw, rh);
            if (rw <= 0 || rh <= 0 || frameBytes == 0) {
                return Status::Error(-1, "Invalid raw pixel file dimensions or format");
            }

            std::ifstream fs(config.deviceId, std::ios::binary | std::ios::ate);
            if (!fs.is_open()) {
                return Status::Error(-1, "Failed to open raw pixel file: " + config.deviceId);
            }
            const auto fileSize = static_cast<size_t>(fs.tellg());
            if (fileSize < frameBytes) {
                return Status::Error(-1, "Raw pixel file is smaller than one frame (" +
                                             std::to_string(fileSize) + " < " + std::to_string(frameBytes) + ")");
            }
            fs.seekg(0, std::ios::beg);

            impl_->rawFile = std::move(fs);
            impl_->rawFileFmt = rawFmt;
            impl_->rawFileW = rw;
            impl_->rawFileH = rh;
            impl_->rawFileFrameBytes = frameBytes;
            impl_->rawFileBuf.resize(frameBytes);
            impl_->config = config;
            impl_->backendName = "rawfile";
            impl_->resolvedType = CaptureDataType::RawFrame;
            impl_->opened = true;
            return Status::Ok();
        }
    }

    // 5. FFmpeg avformat / avdevice (compressed files/URLs, DirectShow fallback, macOS/Linux devices)
    ensureAvDeviceRegistered();

    std::string fmtName;
    std::string inputUrl;
    resolvePlatformVideoInput(config, fmtName, inputUrl);

    const AVInputFormat* ifmt = nullptr;
    if (!fmtName.empty()) {
        ifmt = av_find_input_format(fmtName.c_str());
        if (ifmt == nullptr) {
            return Status::Error(-1, "FFmpeg video input format not found: " + fmtName);
        }
    }

    AVDictionary* opts = nullptr;
    if (config.sourceType == VideoSourceType::Camera || config.sourceType == VideoSourceType::Screen) {
        const std::string fpsStr = std::to_string(config.fps);
        av_dict_set(&opts, "framerate", fpsStr.c_str(), 0);
        if (config.sourceType == VideoSourceType::Camera) {
            const std::string sizeStr = std::to_string(config.width) + "x" + std::to_string(config.height);
            av_dict_set(&opts, "video_size", sizeStr.c_str(), 0);
            av_dict_set(&opts, "pixel_format", "nv12", 0);
        } else if (config.sourceType == VideoSourceType::Screen) {
            if (fmtName == "gdigrab") {
                av_dict_set(&opts, "draw_mouse", config.captureCursor ? "1" : "0", 0);
            } else {
                av_dict_set(&opts, "capture_cursor", config.captureCursor ? "1" : "0", 0);
            }
        }
    }

    AVFormatContext* rawFmt = nullptr;
    int openRet = avformat_open_input(&rawFmt, inputUrl.c_str(), ifmt, &opts);
    av_dict_free(&opts);

    if (openRet < 0 && config.sourceType == VideoSourceType::Camera) {
        AVDictionary* retryOpts = nullptr;
        const std::string fpsStr = std::to_string(config.fps);
        av_dict_set(&retryOpts, "framerate", fpsStr.c_str(), 0);
        openRet = avformat_open_input(&rawFmt, inputUrl.c_str(), ifmt, &retryOpts);
        av_dict_free(&retryOpts);
    }

    if (openRet < 0 || rawFmt == nullptr) {
        return Status::Error(openRet, "avformat_open_input(" + inputUrl + ") failed: " + ffErrorString(openRet));
    }

    FormatCtxPtr fmtCtx(rawFmt);
    const int infoRet = avformat_find_stream_info(fmtCtx.get(), nullptr);
    if (infoRet < 0) {
        return Status::Error(infoRet, "avformat_find_stream_info failed: " + ffErrorString(infoRet));
    }

    const int streamIdx = av_find_best_stream(fmtCtx.get(), AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
    if (streamIdx < 0) {
        return Status::Error(-1, "No video stream found in input: " + inputUrl);
    }

    PacketPtr avPacket(av_packet_alloc());
    if (!avPacket) {
        return Status::Error(-1, "Failed to allocate capture AVPacket");
    }

    const AVCodecID streamCodecId = fmtCtx->streams[streamIdx]->codecpar->codec_id;
    const bool isPassthroughCodec = (streamCodecId == AV_CODEC_ID_H264 || streamCodecId == AV_CODEC_ID_HEVC);
    const bool wantCompressed =
        (config.sourceType == VideoSourceType::FileOrUrl) &&
        (config.dataType == CaptureDataType::Compressed ||
         (config.dataType == CaptureDataType::Auto && isPassthroughCodec));

    impl_->fmtCtx = std::move(fmtCtx);
    impl_->avPacket = std::move(avPacket);
    impl_->videoStreamIndex = streamIdx;
    impl_->config = config;

    if (wantCompressed) {
        if (auto st = impl_->initAnnexBBsf(); !st) {
            close();
            return st;
        }
        impl_->resolvedType = CaptureDataType::Compressed;
        impl_->backendName = "demux_passthrough";
        impl_->opened = true;
        return Status::Ok();
    }

    if (auto st = impl_->ensureDecoderForFmtCtx(); !st) {
        close();
        return st;
    }

    impl_->resolvedType = CaptureDataType::RawFrame;
    impl_->backendName = fmtName.empty()
                             ? (impl_->fmtCtx->iformat && impl_->fmtCtx->iformat->name
                                    ? std::string(impl_->fmtCtx->iformat->name)
                                    : std::string("avformat"))
                             : fmtName;
    impl_->opened = true;
    return Status::Ok();
}

Status VideoCapture::start(FrameCallback onFrame) {
    if (!isOpen()) {
        return Status::Error(-1, "VideoCapture is not open");
    }
    if (!onFrame) {
        return Status::Error(-1, "VideoCapture requires a non-empty frame callback");
    }
    if (isRunning()) {
        return Status::Ok();
    }

    // If a compressed file was opened with Auto, allow caller explicitly invoking start(FrameCallback)
    // to decode into RawFrameView cleanly.
    if (impl_->resolvedType == CaptureDataType::Compressed) {
        if (impl_->config.dataType == CaptureDataType::Compressed) {
            return Status::Error(-1, "Capture opened as Compressed; use start(PacketCallback) or start(DataCallback)");
        }
        if (auto st = impl_->ensureDecoderForFmtCtx(); !st) {
            return st;
        }
        impl_->resolvedType = CaptureDataType::RawFrame;
    }

    impl_->frameCallback = std::move(onFrame);
    impl_->packetCallback = nullptr;
    impl_->dataCallback = nullptr;
    impl_->running.store(true, std::memory_order_release);

#if defined(_WIN32)
    if (impl_->winScreen) {
        auto st = impl_->winScreen->start([this](const RawVideoFrameView& raw, int64_t ptsUs) {
            if (impl_->running.load(std::memory_order_acquire)) {
                impl_->emitTransformed(raw, ptsUs);
            }
        });
        if (!st) {
            impl_->running.store(false, std::memory_order_release);
            impl_->frameCallback = nullptr;
            return st;
        }
        return Status::Ok();
    }
    if (impl_->winMfCamera) {
        auto st = impl_->winMfCamera->start([this](const RawVideoFrameView& raw, int64_t ptsUs) {
            if (impl_->running.load(std::memory_order_acquire)) {
                impl_->emitTransformed(raw, ptsUs);
            }
        });
        if (!st) {
            impl_->running.store(false, std::memory_order_release);
            impl_->frameCallback = nullptr;
            return st;
        }
        return Status::Ok();
    }
#endif

    impl_->worker = std::thread([this]() {
        if (impl_->config.sourceType == VideoSourceType::Synthetic) {
            impl_->runSyntheticLoop();
        } else if (impl_->rawFile.is_open()) {
            impl_->runRawFileLoop();
        } else {
            impl_->runAvFormatLoop();
        }
    });
    return Status::Ok();
}

Status VideoCapture::start(PacketCallback onPacket) {
    if (!isOpen()) {
        return Status::Error(-1, "VideoCapture is not open");
    }
    if (!onPacket) {
        return Status::Error(-1, "VideoCapture requires a non-empty packet callback");
    }
    if (impl_->resolvedType != CaptureDataType::Compressed) {
        return Status::Error(-1, "Capture is delivering RawFrame (not Compressed); use start(FrameCallback) or start(DataCallback)");
    }
    if (isRunning()) {
        return Status::Ok();
    }

    impl_->frameCallback = nullptr;
    impl_->packetCallback = std::move(onPacket);
    impl_->dataCallback = nullptr;
    impl_->running.store(true, std::memory_order_release);
    impl_->worker = std::thread([this]() { impl_->runCompressedDemuxLoop(); });
    return Status::Ok();
}

Status VideoCapture::start(DataCallback onData) {
    if (!isOpen()) {
        return Status::Error(-1, "VideoCapture is not open");
    }
    if (!onData) {
        return Status::Error(-1, "VideoCapture requires a non-empty data callback");
    }
    if (isRunning()) {
        return Status::Ok();
    }

    impl_->frameCallback = nullptr;
    impl_->packetCallback = nullptr;
    impl_->dataCallback = std::move(onData);
    impl_->running.store(true, std::memory_order_release);

#if defined(_WIN32)
    if (impl_->winScreen) {
        auto st = impl_->winScreen->start([this](const RawVideoFrameView& raw, int64_t ptsUs) {
            if (impl_->running.load(std::memory_order_acquire)) {
                impl_->emitTransformed(raw, ptsUs);
            }
        });
        if (!st) {
            impl_->running.store(false, std::memory_order_release);
            impl_->dataCallback = nullptr;
            return st;
        }
        return Status::Ok();
    }
    if (impl_->winMfCamera) {
        auto st = impl_->winMfCamera->start([this](const RawVideoFrameView& raw, int64_t ptsUs) {
            if (impl_->running.load(std::memory_order_acquire)) {
                impl_->emitTransformed(raw, ptsUs);
            }
        });
        if (!st) {
            impl_->running.store(false, std::memory_order_release);
            impl_->dataCallback = nullptr;
            return st;
        }
        return Status::Ok();
    }
#endif

    impl_->worker = std::thread([this]() {
        if (impl_->config.sourceType == VideoSourceType::Synthetic) {
            impl_->runSyntheticLoop();
        } else if (impl_->rawFile.is_open()) {
            impl_->runRawFileLoop();
        } else if (impl_->resolvedType == CaptureDataType::Compressed) {
            impl_->runCompressedDemuxLoop();
        } else {
            impl_->runAvFormatLoop();
        }
    });
    return Status::Ok();
}

void VideoCapture::stop() noexcept {
    if (impl_) {
        impl_->stopThread();
    }
}

void VideoCapture::close() noexcept {
    if (impl_) {
        impl_->closeAll();
    }
}

bool VideoCapture::isOpen() const noexcept {
    return impl_ && impl_->opened;
}

bool VideoCapture::isRunning() const noexcept {
    return impl_ && impl_->running.load(std::memory_order_acquire);
}

std::string_view VideoCapture::activeBackendName() const noexcept {
    if (!impl_) return {};
#if defined(_WIN32)
    if (impl_->winMfCamera && impl_->winMfCamera->isOpen()) {
        return impl_->winMfCamera->backendName();
    }
#endif
    return std::string_view(impl_->backendName);
}

CaptureDataType VideoCapture::resolvedDataType() const noexcept {
    return impl_ ? impl_->resolvedType : CaptureDataType::RawFrame;
}

VideoCodec VideoCapture::compressedCodec() const noexcept {
    return impl_ ? impl_->encodedCodec : VideoCodec::H264;
}

const VideoCaptureConfig& VideoCapture::config() const noexcept {
    static const VideoCaptureConfig kEmpty{};
    return impl_ ? impl_->config : kEmpty;
}

} // namespace fluxrtc
