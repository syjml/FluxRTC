//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#include <fluxrtc/video_capture.hpp>

#include <fluxrtc/video_converter.hpp>

#if defined(_WIN32)
#include "WinScreenCapture.hpp"
#endif

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavdevice/avdevice.h>
#include <libavformat/avformat.h>
#include <libavutil/dict.h>
#include <libavutil/error.h>
#include <libavutil/imgutils.h>
#include <libavutil/pixfmt.h>
#include <libswscale/swscale.h>
}

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstring>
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

using FormatCtxPtr = std::unique_ptr<AVFormatContext, AVFormatContextDeleter>;
using CodecCtxPtr  = std::unique_ptr<AVCodecContext, AVCodecContextDeleter>;
using FramePtr     = std::unique_ptr<AVFrame, AVFrameDeleter>;
using PacketPtr    = std::unique_ptr<AVPacket, AVPacketDeleter>;
using SwsPtr       = std::unique_ptr<SwsContext, SwsContextDeleter>;

std::string ffErrorString(int errnum) {
    char buf[AV_ERROR_MAX_STRING_SIZE]{};
    av_strerror(errnum, buf, sizeof(buf));
    return std::string(buf);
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

    // FFmpeg state (unused in Synthetic mode)
    FormatCtxPtr fmtCtx{};
    CodecCtxPtr decCtx{};
    FramePtr avFrame{};
    PacketPtr avPacket{};
    SwsPtr sws{};
    int videoStreamIndex{-1};
    int32_t swsSrcW{0};
    int32_t swsSrcH{0};
    AVPixelFormat swsSrcFmt{AV_PIX_FMT_NONE};

    // Output staging frames
    RawVideoFrame workFrame{};
    RawVideoFrame convertedFrame{};
    RawVideoFrame rotatedFrame{};

#if defined(_WIN32)
    // Native Windows screen capture backend (WGC / DXGI / GDI)
    std::unique_ptr<detail::WinScreenCapturer> winScreen{};
#endif

    // Capture thread lifecycle
    std::atomic<bool> running{false};
    std::mutex sleepMutex{};
    std::condition_variable sleepCv{};
    std::thread worker{};
    FrameCallback callback{};

    void stopThread() noexcept {
        running.store(false, std::memory_order_release);
#if defined(_WIN32)
        if (winScreen) {
            winScreen->stop();
        }
#endif
        sleepCv.notify_all();
        if (worker.joinable()) {
            worker.join();
        }
        callback = nullptr;
    }

    void closeAll() noexcept {
        stopThread();
#if defined(_WIN32)
        if (winScreen) {
            winScreen->close();
            winScreen.reset();
        }
#endif
        fmtCtx.reset();
        decCtx.reset();
        avFrame.reset();
        avPacket.reset();
        sws.reset();
        videoStreamIndex = -1;
        swsSrcW = 0;
        swsSrcH = 0;
        swsSrcFmt = AV_PIX_FMT_NONE;
        workFrame.reset();
        convertedFrame.reset();
        rotatedFrame.reset();
        backendName.clear();
        opened = false;
    }

    void emitTransformed(const RawVideoFrameView& rawSrc, int64_t ptsUs) {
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
            if (callback) {
                callback(convertedFrame.view());
            }
            return;
        }

        if (rotatedFrame.width() != rotW ||
            rotatedFrame.height() != rotH ||
            rotatedFrame.format() != config.outputFormat) {
            rotatedFrame.allocate(config.outputFormat, rotW, rotH, ptsUs);
        }
        rotatedFrame.setPts(ptsUs);

        if (VideoConverter::rotate(convertedFrame.view(), rotatedFrame.mutableView(), config.rotation).ok()) {
            if (callback) {
                callback(rotatedFrame.view());
            }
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

        // Convert exotic camera/file formats (e.g. UYVY422) into I420 via libswscale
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
#else
    std::vector<VideoDeviceInfo> result;
#if defined(_WIN32)
    const char* fmtName = "dshow";
#else
    const char* fmtName = "v4l2";
#endif
    const AVInputFormat* ifmt = av_find_input_format(fmtName);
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
#if defined(_WIN32)
    auto screens = detail::enumerateWinScreenDevices();
    result.insert(result.end(),
                  std::make_move_iterator(screens.begin()),
                  std::make_move_iterator(screens.end()));
#endif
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

    if (config.sourceType == VideoSourceType::Synthetic) {
        impl_->config = config;
        impl_->backendName = "synthetic";
        impl_->opened = true;
        return Status::Ok();
    }

    if (config.sourceType == VideoSourceType::FileOrUrl && config.deviceId.empty()) {
        return Status::Error(-1, "VideoCapture FileOrUrl requires a non-empty deviceId/path");
    }

    if (config.sourceType == VideoSourceType::Screen && config.inputFormatOverride.empty()) {
#if defined(_WIN32)
        std::unique_ptr<detail::WinScreenCapturer> winScreen;
        if (auto st = detail::openWinScreenCapturer(config, winScreen); !st) {
            return st;
        }
        impl_->winScreen = std::move(winScreen);
        impl_->config = config;
        impl_->backendName = std::string(impl_->winScreen->backendName());
        impl_->opened = true;
        return Status::Ok();
#else
        if (config.screenBackend != ScreenCaptureBackend::Default) {
            return Status::Error(-1, "ScreenCaptureBackend::WGC/DXGI/GDI are only supported on Windows");
        }
#endif
    }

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

    // Retry camera open without forced pixel_format if the device prefers another native format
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

    const AVCodec* decoder = nullptr;
    const int streamIdx = av_find_best_stream(fmtCtx.get(), AVMEDIA_TYPE_VIDEO, -1, -1, &decoder, 0);
    if (streamIdx < 0 || decoder == nullptr) {
        return Status::Error(-1, "No decodable video stream found in input: " + inputUrl);
    }

    CodecCtxPtr decCtx(avcodec_alloc_context3(decoder));
    if (!decCtx) {
        return Status::Error(-1, "Failed to allocate video capture decoder context");
    }
    if (const int cpRet = avcodec_parameters_to_context(decCtx.get(), fmtCtx->streams[streamIdx]->codecpar);
        cpRet < 0) {
        return Status::Error(cpRet, "avcodec_parameters_to_context failed: " + ffErrorString(cpRet));
    }
    decCtx->thread_count = 1;
    if (const int decRet = avcodec_open2(decCtx.get(), decoder, nullptr); decRet < 0) {
        return Status::Error(decRet, "avcodec_open2(capture) failed: " + ffErrorString(decRet));
    }

    FramePtr avFrame(av_frame_alloc());
    PacketPtr avPacket(av_packet_alloc());
    if (!avFrame || !avPacket) {
        return Status::Error(-1, "Failed to allocate capture AVFrame/AVPacket");
    }

    impl_->fmtCtx = std::move(fmtCtx);
    impl_->decCtx = std::move(decCtx);
    impl_->avFrame = std::move(avFrame);
    impl_->avPacket = std::move(avPacket);
    impl_->videoStreamIndex = streamIdx;
    impl_->config = config;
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

    impl_->callback = std::move(onFrame);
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
            impl_->callback = nullptr;
            return st;
        }
        return Status::Ok();
    }
#endif
    impl_->worker = std::thread([this]() {
        if (impl_->config.sourceType == VideoSourceType::Synthetic) {
            impl_->runSyntheticLoop();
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
    return impl_ ? std::string_view(impl_->backendName) : std::string_view{};
}

const VideoCaptureConfig& VideoCapture::config() const noexcept {
    static const VideoCaptureConfig kEmpty{};
    return impl_ ? impl_->config : kEmpty;
}

} // namespace fluxrtc
