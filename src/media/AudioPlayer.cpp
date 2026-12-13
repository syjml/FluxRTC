//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#include <fluxrtc/audio_player.hpp>

extern "C" {
#include <libavutil/audio_fifo.h>
#include <libavutil/channel_layout.h>
#include <libavutil/error.h>
#include <libavutil/samplefmt.h>
#include <libswresample/swresample.h>
}

#if defined(__APPLE__)
#include <AudioToolbox/AudioQueue.h>
#endif

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>

namespace fluxrtc {

namespace {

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

using SwrPtr  = std::unique_ptr<SwrContext, SwrContextDeleter>;
using FifoPtr = std::unique_ptr<AVAudioFifo, AVAudioFifoDeleter>;

AVSampleFormat toAvSampleFmt(AudioSampleFormat fmt) noexcept {
    switch (fmt) {
        case AudioSampleFormat::S16:           return AV_SAMPLE_FMT_S16;
        case AudioSampleFormat::Float32:       return AV_SAMPLE_FMT_FLT;
        case AudioSampleFormat::S16Planar:     return AV_SAMPLE_FMT_S16P;
        case AudioSampleFormat::Float32Planar: return AV_SAMPLE_FMT_FLTP;
        case AudioSampleFormat::Unknown:
        default:                               return AV_SAMPLE_FMT_NONE;
    }
}

void applyGainAndMute(uint8_t* dst, size_t byteCount, AudioSampleFormat fmt, float gain, bool muted) noexcept {
    if (muted || gain <= 0.0f) {
        std::memset(dst, 0, byteCount);
        return;
    }
    if (std::fabs(gain - 1.0f) < 1e-4f) {
        return;
    }
    if (fmt == AudioSampleFormat::S16) {
        auto* samples = reinterpret_cast<int16_t*>(dst);
        const size_t n = byteCount / sizeof(int16_t);
        for (size_t i = 0; i < n; ++i) {
            const float scaled = std::clamp(static_cast<float>(samples[i]) * gain, -32768.0f, 32767.0f);
            samples[i] = static_cast<int16_t>(scaled);
        }
    } else if (fmt == AudioSampleFormat::Float32) {
        auto* samples = reinterpret_cast<float*>(dst);
        const size_t n = byteCount / sizeof(float);
        for (size_t i = 0; i < n; ++i) {
            samples[i] = std::clamp(samples[i] * gain, -1.0f, 1.0f);
        }
    }
}

} // namespace

// ===========================================================================
// AudioPlayer::Impl
// ===========================================================================
struct AudioPlayer::Impl {
    AudioPlayerConfig config{};
    RenderCallback renderCallback{};
    bool opened{false};
    bool useAppleAudioQueue{false};
    std::string backendName{};

    int32_t frameSamples{960};
    int32_t maxBufferSamples{9600};

    std::atomic<bool> playing{false};
    std::atomic<float> volume{1.0f};
    std::atomic<bool> muted{false};

    mutable std::mutex fifoMutex{};
    FifoPtr fifo{};
    SwrPtr swr{};
    AVSampleFormat swrInFmt{AV_SAMPLE_FMT_NONE};
    int32_t swrInRate{0};
    int32_t swrInChannels{0};

    int64_t renderedSamples{0};

    // Timed software sink thread
    std::mutex sleepMutex{};
    std::condition_variable sleepCv{};
    std::thread sinkThread{};

#if defined(__APPLE__)
    static constexpr int kNumQueueBuffers = 3;
    AudioQueueRef audioQueue{nullptr};
    std::array<AudioQueueBufferRef, kNumQueueBuffers> queueBuffers{};

    static void appleAudioQueueCallback(void* userData, AudioQueueRef aq, AudioQueueBufferRef buf) {
        auto* self = static_cast<Impl*>(userData);
        if (self == nullptr || !self->playing.load(std::memory_order_acquire)) {
            return;
        }
        self->pullChunk(static_cast<uint8_t*>(buf->mAudioData), buf->mAudioDataBytesCapacity);
        buf->mAudioDataByteSize = buf->mAudioDataBytesCapacity;
        AudioQueueEnqueueBuffer(aq, buf, 0, nullptr);
    }
#endif

    void pullChunk(uint8_t* dst, size_t byteCapacity) {
        const int32_t bps = audioBytesPerSample(config.format);
        const int32_t frameBytes = frameSamples * config.channels * bps;
        const size_t targetBytes = std::min(byteCapacity, static_cast<size_t>(frameBytes));
        const int32_t targetSamples = static_cast<int32_t>(targetBytes) / (config.channels * bps);

        std::memset(dst, 0, byteCapacity);
        {
            std::lock_guard<std::mutex> lock(fifoMutex);
            if (fifo) {
                const int avail = av_audio_fifo_size(fifo.get());
                const int toRead = std::min(avail, targetSamples);
                if (toRead > 0) {
                    void* planes[1] = {dst};
                    av_audio_fifo_read(fifo.get(), planes, toRead);
                }
            }
        }

        const float g = volume.load(std::memory_order_relaxed);
        const bool m = muted.load(std::memory_order_relaxed);
        applyGainAndMute(dst, targetBytes, config.format, g, m);

        if (renderCallback) {
            RawAudioFrameView view{};
            view.data[0] = dst;
            view.sampleRate = config.sampleRate;
            view.channels = config.channels;
            view.samplesPerChannel = targetSamples;
            view.format = config.format;
            view.pts = renderedSamples;
            renderCallback(view);
        }
        renderedSamples += targetSamples;
    }

    bool ensureResamplerLocked(AVSampleFormat inFmt, int32_t inRate, int32_t inChannels) {
        if (swr && swrInFmt == inFmt && swrInRate == inRate && swrInChannels == inChannels) {
            return true;
        }
        AVChannelLayout outLayout{};
        av_channel_layout_default(&outLayout, config.channels);
        AVChannelLayout inLayout{};
        av_channel_layout_default(&inLayout, inChannels);

        SwrContext* rawSwr = nullptr;
        const int ret = swr_alloc_set_opts2(
            &rawSwr,
            &outLayout,
            toAvSampleFmt(config.format),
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
        swrInChannels = inChannels;
        return true;
    }

    void runSinkLoop() {
        const int32_t bps = audioBytesPerSample(config.format);
        std::vector<uint8_t> chunk(static_cast<size_t>(frameSamples) * config.channels * bps, 0);
        const auto period = std::chrono::microseconds(
            static_cast<int64_t>(frameSamples) * 1'000'000 / std::max(1, config.sampleRate));
        auto nextTick = std::chrono::steady_clock::now();

        while (playing.load(std::memory_order_acquire)) {
            pullChunk(chunk.data(), chunk.size());
            nextTick += period;
            std::unique_lock<std::mutex> lock(sleepMutex);
            sleepCv.wait_until(lock, nextTick, [this]() {
                return !playing.load(std::memory_order_acquire);
            });
        }
    }

    void stopPlayback() noexcept {
        if (!playing.exchange(false, std::memory_order_acq_rel)) {
            return;
        }
#if defined(__APPLE__)
        if (useAppleAudioQueue && audioQueue != nullptr) {
            AudioQueueStop(audioQueue, true);
        }
#endif
        sleepCv.notify_all();
        if (sinkThread.joinable()) {
            sinkThread.join();
        }
    }

    void closeAll() noexcept {
        stopPlayback();
#if defined(__APPLE__)
        if (audioQueue != nullptr) {
            AudioQueueDispose(audioQueue, true);
            audioQueue = nullptr;
            queueBuffers.fill(nullptr);
        }
        useAppleAudioQueue = false;
#endif
        {
            std::lock_guard<std::mutex> lock(fifoMutex);
            fifo.reset();
            swr.reset();
            swrInFmt = AV_SAMPLE_FMT_NONE;
            swrInRate = 0;
            swrInChannels = 0;
        }
        renderCallback = nullptr;
        backendName.clear();
        renderedSamples = 0;
        opened = false;
    }
};

AudioPlayer::AudioPlayer() : impl_(std::make_unique<Impl>()) {}
AudioPlayer::~AudioPlayer() {
    close();
}
AudioPlayer::AudioPlayer(AudioPlayer&&) noexcept = default;
AudioPlayer& AudioPlayer::operator=(AudioPlayer&&) noexcept = default;

Status AudioPlayer::open(const AudioPlayerConfig& config, RenderCallback onRender) {
    close();

    if (config.sampleRate <= 0 || config.channels <= 0 || config.channels > 2 ||
        config.frameDurationMs <= 0 || config.maxBufferMs < config.frameDurationMs) {
        return Status::Error(-1, "Invalid AudioPlayerConfig parameters");
    }
    if (isAudioPlanar(config.format) || toAvSampleFmt(config.format) == AV_SAMPLE_FMT_NONE) {
        return Status::Error(-1, "AudioPlayer format must be interleaved S16 or Float32");
    }

    const int32_t fs = std::max(1, (config.sampleRate * config.frameDurationMs) / 1000);
    const int32_t maxSamples = std::max(fs * 2, (config.sampleRate * config.maxBufferMs) / 1000);

    FifoPtr fifo(av_audio_fifo_alloc(toAvSampleFmt(config.format), config.channels, maxSamples));
    if (!fifo) {
        return Status::Error(-1, "Failed to allocate AudioPlayer FIFO");
    }

    impl_->config = config;
    impl_->renderCallback = std::move(onRender);
    impl_->frameSamples = fs;
    impl_->maxBufferSamples = maxSamples;
    impl_->fifo = std::move(fifo);
    impl_->volume.store(std::clamp(config.volume, 0.0f, 2.0f), std::memory_order_relaxed);
    impl_->muted.store(config.muted, std::memory_order_relaxed);
    impl_->renderedSamples = 0;
    impl_->useAppleAudioQueue = false;

#if defined(__APPLE__)
    if (config.backend == AudioOutputBackend::Default) {
        AudioStreamBasicDescription desc{};
        desc.mSampleRate = static_cast<Float64>(config.sampleRate);
        desc.mFormatID = kAudioFormatLinearPCM;
        desc.mFormatFlags = (config.format == AudioSampleFormat::Float32)
                                ? (kLinearPCMFormatFlagIsFloat | kLinearPCMFormatFlagIsPacked)
                                : (kLinearPCMFormatFlagIsSignedInteger | kLinearPCMFormatFlagIsPacked);
        desc.mFramesPerPacket = 1;
        desc.mChannelsPerFrame = static_cast<UInt32>(config.channels);
        desc.mBitsPerChannel = static_cast<UInt32>(audioBytesPerSample(config.format) * 8);
        desc.mBytesPerFrame = static_cast<UInt32>(config.channels * audioBytesPerSample(config.format));
        desc.mBytesPerPacket = desc.mBytesPerFrame;

        AudioQueueRef aq = nullptr;
        const OSStatus aqStatus = AudioQueueNewOutput(
            &desc, &Impl::appleAudioQueueCallback, impl_.get(), nullptr, nullptr, 0, &aq);
        if (aqStatus == noErr && aq != nullptr) {
            const UInt32 bufBytes = static_cast<UInt32>(fs) * desc.mBytesPerFrame;
            bool allocOk = true;
            for (int i = 0; i < Impl::kNumQueueBuffers; ++i) {
                if (AudioQueueAllocateBuffer(aq, bufBytes, &impl_->queueBuffers[i]) != noErr) {
                    allocOk = false;
                    break;
                }
            }
            if (allocOk) {
                impl_->audioQueue = aq;
                impl_->useAppleAudioQueue = true;
                impl_->backendName = "coreaudio";
            } else {
                AudioQueueDispose(aq, true);
                impl_->queueBuffers.fill(nullptr);
            }
        }
    }
#endif

    if (impl_->backendName.empty()) {
        impl_->backendName = "callback_sink";
    }
    impl_->opened = true;
    return Status::Ok();
}

Status AudioPlayer::start() {
    if (!isOpen()) {
        return Status::Error(-1, "AudioPlayer is not open");
    }
    if (isPlaying()) {
        return Status::Ok();
    }

    impl_->playing.store(true, std::memory_order_release);

#if defined(__APPLE__)
    if (impl_->useAppleAudioQueue && impl_->audioQueue != nullptr) {
        for (int i = 0; i < Impl::kNumQueueBuffers; ++i) {
            AudioQueueBufferRef buf = impl_->queueBuffers[i];
            std::memset(buf->mAudioData, 0, buf->mAudioDataBytesCapacity);
            buf->mAudioDataByteSize = buf->mAudioDataBytesCapacity;
            AudioQueueEnqueueBuffer(impl_->audioQueue, buf, 0, nullptr);
        }
        const OSStatus st = AudioQueueStart(impl_->audioQueue, nullptr);
        if (st != noErr) {
            impl_->playing.store(false, std::memory_order_release);
            return Status::Error(static_cast<int32_t>(st), "AudioQueueStart failed");
        }
        return Status::Ok();
    }
#endif

    impl_->sinkThread = std::thread([this]() { impl_->runSinkLoop(); });
    return Status::Ok();
}

void AudioPlayer::stop() noexcept {
    if (impl_) {
        impl_->stopPlayback();
    }
}

void AudioPlayer::close() noexcept {
    if (impl_) {
        impl_->closeAll();
    }
}

Status AudioPlayer::push(const RawAudioFrameView& pcm) {
    if (!isOpen()) {
        return Status::Error(-1, "AudioPlayer is not open");
    }
    if (!pcm.isValid()) {
        return Status::Error(-1, "Invalid input RawAudioFrameView");
    }
    const AVSampleFormat inFmt = toAvSampleFmt(pcm.format);
    if (inFmt == AV_SAMPLE_FMT_NONE) {
        return Status::Error(-1, "Unsupported input AudioSampleFormat");
    }

    std::lock_guard<std::mutex> lock(impl_->fifoMutex);
    if (!impl_->fifo) {
        return Status::Error(-1, "AudioPlayer FIFO unavailable");
    }

    // Fast path: input format/rate/channels already match player output
    if (pcm.format == impl_->config.format &&
        pcm.sampleRate == impl_->config.sampleRate &&
        pcm.channels == impl_->config.channels) {
        const int needed = av_audio_fifo_size(impl_->fifo.get()) + pcm.samplesPerChannel;
        if (av_audio_fifo_realloc(impl_->fifo.get(), needed) < 0) {
            return Status::Error(-1, "av_audio_fifo_realloc failed");
        }
        void* planes[1] = {const_cast<uint8_t*>(pcm.data[0])};
        av_audio_fifo_write(impl_->fifo.get(), planes, pcm.samplesPerChannel);
    } else {
        if (!impl_->ensureResamplerLocked(inFmt, pcm.sampleRate, pcm.channels)) {
            return Status::Error(-1, "AudioPlayer resampler init failed");
        }
        const int64_t delay = swr_get_delay(impl_->swr.get(), pcm.sampleRate);
        const int maxOut = static_cast<int>(
            av_rescale_rnd(delay + pcm.samplesPerChannel, impl_->config.sampleRate, pcm.sampleRate, AV_ROUND_UP));

        uint8_t** converted = nullptr;
        int linesize = 0;
        if (av_samples_alloc_array_and_samples(
                &converted, &linesize, impl_->config.channels, std::max(1, maxOut),
                toAvSampleFmt(impl_->config.format), 0) < 0) {
            return Status::Error(-1, "AudioPlayer resample buffer allocation failed");
        }

        const uint8_t* inPlanes[4] = {pcm.data[0], pcm.data[1], pcm.data[2], pcm.data[3]};
        const int outCount = swr_convert(
            impl_->swr.get(), converted, std::max(1, maxOut), inPlanes, pcm.samplesPerChannel);
        if (outCount > 0) {
            const int needed = av_audio_fifo_size(impl_->fifo.get()) + outCount;
            if (av_audio_fifo_realloc(impl_->fifo.get(), needed) >= 0) {
                av_audio_fifo_write(impl_->fifo.get(), reinterpret_cast<void**>(converted), outCount);
            }
        }
        av_freep(&converted[0]);
        av_freep(&converted);
    }

    // Enforce maxBufferMs cap to prevent latency build-up in real-time RTC playback
    const int excess = av_audio_fifo_size(impl_->fifo.get()) - impl_->maxBufferSamples;
    if (excess > 0) {
        av_audio_fifo_drain(impl_->fifo.get(), excess);
    }
    return Status::Ok();
}

void AudioPlayer::clear() noexcept {
    if (!impl_) return;
    std::lock_guard<std::mutex> lock(impl_->fifoMutex);
    if (impl_->fifo) {
        av_audio_fifo_reset(impl_->fifo.get());
    }
}

void AudioPlayer::setVolume(float volume) noexcept {
    if (impl_) {
        impl_->volume.store(std::clamp(volume, 0.0f, 2.0f), std::memory_order_relaxed);
    }
}

float AudioPlayer::volume() const noexcept {
    return impl_ ? impl_->volume.load(std::memory_order_relaxed) : 0.0f;
}

void AudioPlayer::setMuted(bool muted) noexcept {
    if (impl_) {
        impl_->muted.store(muted, std::memory_order_relaxed);
    }
}

bool AudioPlayer::isMuted() const noexcept {
    return impl_ && impl_->muted.load(std::memory_order_relaxed);
}

int32_t AudioPlayer::bufferedMs() const noexcept {
    if (!impl_ || !impl_->opened || impl_->config.sampleRate <= 0) {
        return 0;
    }
    std::lock_guard<std::mutex> lock(impl_->fifoMutex);
    if (!impl_->fifo) {
        return 0;
    }
    const int samples = av_audio_fifo_size(impl_->fifo.get());
    return static_cast<int32_t>((static_cast<int64_t>(samples) * 1000) / impl_->config.sampleRate);
}

bool AudioPlayer::isOpen() const noexcept {
    return impl_ && impl_->opened;
}

bool AudioPlayer::isPlaying() const noexcept {
    return impl_ && impl_->playing.load(std::memory_order_acquire);
}

std::string_view AudioPlayer::activeBackendName() const noexcept {
    return impl_ ? std::string_view(impl_->backendName) : std::string_view{};
}

const AudioPlayerConfig& AudioPlayer::config() const noexcept {
    static const AudioPlayerConfig kEmpty{};
    return impl_ ? impl_->config : kEmpty;
}

} // namespace fluxrtc
