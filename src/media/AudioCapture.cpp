//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#include <fluxrtc/audio_capture.hpp>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavdevice/avdevice.h>
#include <libavformat/avformat.h>
#include <libavutil/audio_fifo.h>
#include <libavutil/channel_layout.h>
#include <libavutil/error.h>
#include <libavutil/samplefmt.h>
#include <libswresample/swresample.h>
}

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace fluxrtc {

#if defined(__APPLE__)
namespace detail {
std::vector<AudioDeviceInfo> enumerateAppleAudioDevices();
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
struct SwrContextDeleter {
    void operator()(SwrContext* s) const noexcept {
        swr_free(&s);
    }
};
struct AVAudioFifoDeleter {
    void operator()(AVAudioFifo* f) const noexcept {
        if (f != nullptr) {
            av_audio_fifo_free(f);
        }
    }
};

using FormatCtxPtr = std::unique_ptr<AVFormatContext, AVFormatContextDeleter>;
using CodecCtxPtr  = std::unique_ptr<AVCodecContext, AVCodecContextDeleter>;
using FramePtr     = std::unique_ptr<AVFrame, AVFrameDeleter>;
using PacketPtr    = std::unique_ptr<AVPacket, AVPacketDeleter>;
using SwrPtr       = std::unique_ptr<SwrContext, SwrContextDeleter>;
using FifoPtr      = std::unique_ptr<AVAudioFifo, AVAudioFifoDeleter>;

std::string ffErrorString(int errnum) {
    char buf[AV_ERROR_MAX_STRING_SIZE]{};
    av_strerror(errnum, buf, sizeof(buf));
    return std::string(buf);
}

AVSampleFormat toAvSampleFmt(AudioSampleFormat fmt) noexcept {
    switch (fmt) {
        case AudioSampleFormat::S16:     return AV_SAMPLE_FMT_S16;
        case AudioSampleFormat::Float32: return AV_SAMPLE_FMT_FLT;
        default:                         return AV_SAMPLE_FMT_NONE;
    }
}

void resolvePlatformAudioInput(const AudioCaptureConfig& cfg,
                               std::string& outFormatName,
                               std::string& outInputUrl) {
    outFormatName = cfg.inputFormatOverride;
    if (cfg.sourceType == AudioSourceType::FileOrUrl) {
        outInputUrl = cfg.deviceId;
        return;
    }

#if defined(__APPLE__)
    if (outFormatName.empty()) {
        outFormatName = "avfoundation";
    }
    outInputUrl = "none:" + (cfg.deviceId.empty() ? std::string("default") : cfg.deviceId);
#elif defined(_WIN32)
    if (outFormatName.empty()) {
        outFormatName = "dshow";
    }
    outInputUrl = cfg.deviceId.empty() ? "audio=default" : ("audio=" + cfg.deviceId);
#else
    if (outFormatName.empty()) {
        outFormatName = av_find_input_format("pulse") ? "pulse" : "alsa";
    }
    outInputUrl = cfg.deviceId.empty() ? "default" : cfg.deviceId;
#endif
}

} // namespace

// ===========================================================================
// AudioCapture::Impl
// ===========================================================================
struct AudioCapture::Impl {
    AudioCaptureConfig config{};
    bool opened{false};
    int32_t frameSamples{960};
    std::string backendName{};

    // FFmpeg state (unused in Synthetic mode)
    FormatCtxPtr fmtCtx{};
    CodecCtxPtr decCtx{};
    FramePtr avFrame{};
    PacketPtr avPacket{};
    SwrPtr swr{};
    FifoPtr fifo{};
    int audioStreamIndex{-1};
    AVSampleFormat swrInFmt{AV_SAMPLE_FMT_NONE};
    int32_t swrInRate{0};
    int32_t swrInChannels{0};

    RawAudioFrame outFrame{};

    // Capture thread lifecycle
    std::atomic<bool> running{false};
    std::mutex sleepMutex{};
    std::condition_variable sleepCv{};
    std::thread worker{};
    FrameCallback callback{};

    void stopThread() noexcept {
        running.store(false, std::memory_order_release);
        sleepCv.notify_all();
        if (worker.joinable()) {
            worker.join();
        }
        callback = nullptr;
    }

    void closeAll() noexcept {
        stopThread();
        fmtCtx.reset();
        decCtx.reset();
        avFrame.reset();
        avPacket.reset();
        swr.reset();
        fifo.reset();
        audioStreamIndex = -1;
        swrInFmt = AV_SAMPLE_FMT_NONE;
        swrInRate = 0;
        swrInChannels = 0;
        outFrame.reset();
        backendName.clear();
        opened = false;
    }

    void waitUntil(std::chrono::steady_clock::time_point target) {
        std::unique_lock<std::mutex> lock(sleepMutex);
        sleepCv.wait_until(lock, target, [this]() {
            return !running.load(std::memory_order_acquire);
        });
    }

    bool ensureResampler(const AVFrame* avf) {
        const auto inFmt = static_cast<AVSampleFormat>(avf->format);
        const int32_t inRate = avf->sample_rate > 0 ? avf->sample_rate : config.sampleRate;
        const int32_t inCh = avf->ch_layout.nb_channels > 0 ? avf->ch_layout.nb_channels : config.channels;
        if (swr && swrInFmt == inFmt && swrInRate == inRate && swrInChannels == inCh) {
            return true;
        }

        AVChannelLayout outLayout{};
        av_channel_layout_default(&outLayout, config.channels);
        AVChannelLayout inLayout{};
        if (avf->ch_layout.nb_channels > 0) {
            av_channel_layout_copy(&inLayout, &avf->ch_layout);
        } else {
            av_channel_layout_default(&inLayout, inCh);
        }

        SwrContext* rawSwr = nullptr;
        const int ret = swr_alloc_set_opts2(
            &rawSwr,
            &outLayout,
            toAvSampleFmt(config.outputFormat),
            config.sampleRate,
            &inLayout,
            inFmt,
            inRate,
            0,
            nullptr);
        av_channel_layout_uninit(&outLayout);
        av_channel_layout_uninit(&inLayout);
        if (ret < 0 || rawSwr == nullptr) {
            return false;
        }

        SwrPtr created(rawSwr);
        if (swr_init(created.get()) < 0) {
            return false;
        }
        swr = std::move(created);
        swrInFmt = inFmt;
        swrInRate = inRate;
        swrInChannels = inCh;
        return true;
    }

    void runSyntheticLoop() {
        outFrame.allocate(config.outputFormat, config.sampleRate, config.channels, frameSamples, 0);
        const auto period = std::chrono::microseconds(
            static_cast<int64_t>(frameSamples) * 1'000'000 / std::max(1, config.sampleRate));
        auto nextTick = std::chrono::steady_clock::now();

        constexpr double kTwoPi = 6.28318530717958647692;
        const double phaseInc = kTwoPi * config.syntheticFrequencyHz / static_cast<double>(config.sampleRate);
        double phase = 0.0;
        int64_t totalSamples = 0;

        while (running.load(std::memory_order_acquire)) {
            if (config.outputFormat == AudioSampleFormat::S16) {
                auto dst = outFrame.mutableS16();
                for (int32_t i = 0; i < frameSamples; ++i) {
                    const auto sample = static_cast<int16_t>(std::sin(phase) * 16000.0);
                    for (int32_t ch = 0; ch < config.channels; ++ch) {
                        dst[static_cast<size_t>(i * config.channels + ch)] = sample;
                    }
                    phase += phaseInc;
                    if (phase >= kTwoPi) phase -= kTwoPi;
                }
            } else {
                auto dst = outFrame.mutableFloat();
                for (int32_t i = 0; i < frameSamples; ++i) {
                    const float sample = static_cast<float>(std::sin(phase) * 0.5);
                    for (int32_t ch = 0; ch < config.channels; ++ch) {
                        dst[static_cast<size_t>(i * config.channels + ch)] = sample;
                    }
                    phase += phaseInc;
                    if (phase >= kTwoPi) phase -= kTwoPi;
                }
            }

            outFrame.setPts(totalSamples);
            if (callback) {
                callback(outFrame.view());
            }

            totalSamples += frameSamples;
            nextTick += period;
            waitUntil(nextTick);
        }
    }

    void runAvFormatLoop() {
        outFrame.allocate(config.outputFormat, config.sampleRate, config.channels, frameSamples, 0);
        const bool paceFile = (config.sourceType == AudioSourceType::FileOrUrl);
        const auto period = std::chrono::microseconds(
            static_cast<int64_t>(frameSamples) * 1'000'000 / std::max(1, config.sampleRate));
        auto nextTick = std::chrono::steady_clock::now();
        int64_t totalSamples = 0;

        while (running.load(std::memory_order_acquire)) {
            const int readRet = av_read_frame(fmtCtx.get(), avPacket.get());
            if (readRet < 0) {
                if (paceFile && config.loopFile && readRet == AVERROR_EOF) {
                    av_seek_frame(fmtCtx.get(), audioStreamIndex, 0, AVSEEK_FLAG_BACKWARD);
                    avcodec_flush_buffers(decCtx.get());
                    continue;
                }
                if (readRet == AVERROR(EAGAIN)) {
                    waitUntil(std::chrono::steady_clock::now() + std::chrono::milliseconds(2));
                    continue;
                }
                break;
            }

            if (avPacket->stream_index != audioStreamIndex) {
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

                if (ensureResampler(avFrame.get())) {
                    const int32_t inRate = avFrame->sample_rate > 0 ? avFrame->sample_rate : config.sampleRate;
                    const int64_t delay = swr_get_delay(swr.get(), inRate);
                    const int maxOut = static_cast<int>(
                        av_rescale_rnd(delay + avFrame->nb_samples, config.sampleRate, inRate, AV_ROUND_UP));

                    uint8_t** converted = nullptr;
                    int linesize = 0;
                    if (av_samples_alloc_array_and_samples(
                            &converted, &linesize, config.channels, std::max(1, maxOut),
                            toAvSampleFmt(config.outputFormat), 0) >= 0) {
                        const int outCount = swr_convert(
                            swr.get(), converted, std::max(1, maxOut),
                            const_cast<const uint8_t**>(avFrame->extended_data), avFrame->nb_samples);
                        if (outCount > 0) {
                            const int needed = av_audio_fifo_size(fifo.get()) + outCount;
                            if (av_audio_fifo_realloc(fifo.get(), needed) >= 0) {
                                av_audio_fifo_write(fifo.get(), reinterpret_cast<void**>(converted), outCount);
                            }
                        }
                        av_freep(&converted[0]);
                        av_freep(&converted);
                    }
                }
                av_frame_unref(avFrame.get());

                while (running.load(std::memory_order_acquire) &&
                       av_audio_fifo_size(fifo.get()) >= frameSamples) {
                    void* dstPlanes[1] = {outFrame.mutableBytes().data()};
                    if (av_audio_fifo_read(fifo.get(), dstPlanes, frameSamples) == frameSamples) {
                        outFrame.setPts(totalSamples);
                        if (callback) {
                            callback(outFrame.view());
                        }
                        totalSamples += frameSamples;
                        if (paceFile) {
                            nextTick += period;
                            waitUntil(nextTick);
                        }
                    }
                }
            }
        }
    }
};

AudioCapture::AudioCapture() : impl_(std::make_unique<Impl>()) {}
AudioCapture::~AudioCapture() {
    close();
}
AudioCapture::AudioCapture(AudioCapture&&) noexcept = default;
AudioCapture& AudioCapture::operator=(AudioCapture&&) noexcept = default;

std::vector<AudioDeviceInfo> AudioCapture::enumerateDevices() {
    ensureAvDeviceRegistered();
#if defined(__APPLE__)
    return detail::enumerateAppleAudioDevices();
#else
    std::vector<AudioDeviceInfo> result;
#if defined(_WIN32)
    const char* fmtName = "dshow";
#else
    const char* fmtName = av_find_input_format("pulse") ? "pulse" : "alsa";
#endif
    const AVInputFormat* ifmt = av_find_input_format(fmtName);
    if (ifmt != nullptr) {
        AVDeviceInfoList* devList = nullptr;
        if (avdevice_list_input_sources(ifmt, nullptr, nullptr, &devList) >= 0 && devList != nullptr) {
            for (int i = 0; i < devList->nb_devices; ++i) {
                const AVDeviceInfo* d = devList->devices[i];
                if (d == nullptr) continue;
                AudioDeviceInfo info{};
                info.id = d->device_name ? d->device_name : "";
                info.name = d->device_description ? d->device_description : info.id;
                info.isDefault = (i == devList->default_device);
                result.push_back(std::move(info));
            }
            avdevice_free_list_devices(&devList);
        }
    }
    return result;
#endif
}

Status AudioCapture::open(const AudioCaptureConfig& config) {
    close();

    if (config.sampleRate <= 0 || config.channels <= 0 || config.channels > 2 || config.frameDurationMs <= 0) {
        return Status::Error(-1, "AudioCapture requires valid sampleRate, 1-2 channels, and frameDurationMs");
    }
    if (toAvSampleFmt(config.outputFormat) == AV_SAMPLE_FMT_NONE) {
        return Status::Error(-1, "AudioCapture outputFormat must be interleaved S16 or Float32");
    }

    const int32_t fs = std::max(1, (config.sampleRate * config.frameDurationMs) / 1000);

    if (config.sourceType == AudioSourceType::Synthetic) {
        impl_->config = config;
        impl_->frameSamples = fs;
        impl_->backendName = "synthetic";
        impl_->opened = true;
        return Status::Ok();
    }

    if (config.sourceType == AudioSourceType::FileOrUrl && config.deviceId.empty()) {
        return Status::Error(-1, "AudioCapture FileOrUrl requires a non-empty deviceId/path");
    }

    ensureAvDeviceRegistered();

    std::string fmtName;
    std::string inputUrl;
    resolvePlatformAudioInput(config, fmtName, inputUrl);

    const AVInputFormat* ifmt = nullptr;
    if (!fmtName.empty()) {
        ifmt = av_find_input_format(fmtName.c_str());
        if (ifmt == nullptr) {
            return Status::Error(-1, "FFmpeg audio input format not found: " + fmtName);
        }
    }

    AVFormatContext* rawFmt = nullptr;
    const int openRet = avformat_open_input(&rawFmt, inputUrl.c_str(), ifmt, nullptr);
    if (openRet < 0 || rawFmt == nullptr) {
        return Status::Error(openRet, "avformat_open_input(" + inputUrl + ") failed: " + ffErrorString(openRet));
    }

    FormatCtxPtr fmtCtx(rawFmt);
    const int infoRet = avformat_find_stream_info(fmtCtx.get(), nullptr);
    if (infoRet < 0) {
        return Status::Error(infoRet, "avformat_find_stream_info(audio) failed: " + ffErrorString(infoRet));
    }

    const AVCodec* decoder = nullptr;
    const int streamIdx = av_find_best_stream(fmtCtx.get(), AVMEDIA_TYPE_AUDIO, -1, -1, &decoder, 0);
    if (streamIdx < 0 || decoder == nullptr) {
        return Status::Error(-1, "No decodable audio stream found in input: " + inputUrl);
    }

    CodecCtxPtr decCtx(avcodec_alloc_context3(decoder));
    if (!decCtx) {
        return Status::Error(-1, "Failed to allocate audio capture decoder context");
    }
    if (const int cpRet = avcodec_parameters_to_context(decCtx.get(), fmtCtx->streams[streamIdx]->codecpar);
        cpRet < 0) {
        return Status::Error(cpRet, "avcodec_parameters_to_context(audio) failed: " + ffErrorString(cpRet));
    }
    if (const int decRet = avcodec_open2(decCtx.get(), decoder, nullptr); decRet < 0) {
        return Status::Error(decRet, "avcodec_open2(audio capture) failed: " + ffErrorString(decRet));
    }

    FramePtr avFrame(av_frame_alloc());
    PacketPtr avPacket(av_packet_alloc());
    FifoPtr fifo(av_audio_fifo_alloc(toAvSampleFmt(config.outputFormat), config.channels, fs * 4));
    if (!avFrame || !avPacket || !fifo) {
        return Status::Error(-1, "Failed to allocate audio capture buffers");
    }

    impl_->fmtCtx = std::move(fmtCtx);
    impl_->decCtx = std::move(decCtx);
    impl_->avFrame = std::move(avFrame);
    impl_->avPacket = std::move(avPacket);
    impl_->fifo = std::move(fifo);
    impl_->audioStreamIndex = streamIdx;
    impl_->frameSamples = fs;
    impl_->config = config;
    impl_->backendName = fmtName.empty()
                             ? (impl_->fmtCtx->iformat && impl_->fmtCtx->iformat->name
                                    ? std::string(impl_->fmtCtx->iformat->name)
                                    : std::string("avformat"))
                             : fmtName;
    impl_->opened = true;
    return Status::Ok();
}

Status AudioCapture::start(FrameCallback onFrame) {
    if (!isOpen()) {
        return Status::Error(-1, "AudioCapture is not open");
    }
    if (!onFrame) {
        return Status::Error(-1, "AudioCapture requires a non-empty frame callback");
    }
    if (isRunning()) {
        return Status::Ok();
    }

    impl_->callback = std::move(onFrame);
    impl_->running.store(true, std::memory_order_release);
    impl_->worker = std::thread([this]() {
        if (impl_->config.sourceType == AudioSourceType::Synthetic) {
            impl_->runSyntheticLoop();
        } else {
            impl_->runAvFormatLoop();
        }
    });
    return Status::Ok();
}

void AudioCapture::stop() noexcept {
    if (impl_) {
        impl_->stopThread();
    }
}

void AudioCapture::close() noexcept {
    if (impl_) {
        impl_->closeAll();
    }
}

bool AudioCapture::isOpen() const noexcept {
    return impl_ && impl_->opened;
}

bool AudioCapture::isRunning() const noexcept {
    return impl_ && impl_->running.load(std::memory_order_acquire);
}

std::string_view AudioCapture::activeBackendName() const noexcept {
    return impl_ ? std::string_view(impl_->backendName) : std::string_view{};
}

const AudioCaptureConfig& AudioCapture::config() const noexcept {
    static const AudioCaptureConfig kEmpty{};
    return impl_ ? impl_->config : kEmpty;
}

} // namespace fluxrtc
