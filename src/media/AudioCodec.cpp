//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#include <fluxrtc/audio_codec.hpp>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/audio_fifo.h>
#include <libavutil/channel_layout.h>
#include <libavutil/error.h>
#include <libavutil/opt.h>
#include <libavutil/samplefmt.h>
#include <libswresample/swresample.h>
}

#include <algorithm>
#include <cstring>
#include <string>
#include <vector>

namespace fluxrtc {

namespace {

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

using CodecCtxPtr = std::unique_ptr<AVCodecContext, AVCodecContextDeleter>;
using FramePtr    = std::unique_ptr<AVFrame, AVFrameDeleter>;
using PacketPtr   = std::unique_ptr<AVPacket, AVPacketDeleter>;
using SwrPtr      = std::unique_ptr<SwrContext, SwrContextDeleter>;
using FifoPtr     = std::unique_ptr<AVAudioFifo, AVAudioFifoDeleter>;

std::string ffErrorString(int errnum) {
    char buf[AV_ERROR_MAX_STRING_SIZE]{};
    av_strerror(errnum, buf, sizeof(buf));
    return std::string(buf);
}

AVCodecID toAvAudioCodecId(AudioCodec codec) noexcept {
    switch (codec) {
        case AudioCodec::Opus:  return AV_CODEC_ID_OPUS;
        case AudioCodec::Aac:   return AV_CODEC_ID_AAC;
        case AudioCodec::Mp3:   return AV_CODEC_ID_MP3;
        case AudioCodec::Speex: return AV_CODEC_ID_SPEEX;
        case AudioCodec::Pcma:  return AV_CODEC_ID_PCM_ALAW;
        case AudioCodec::Pcmu:  return AV_CODEC_ID_PCM_MULAW;
        default:                return AV_CODEC_ID_NONE;
    }
}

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

AVSampleFormat chooseEncoderSampleFmt(const AVCodecContext* ctx, const AVCodec* codec) noexcept {
    std::vector<AVSampleFormat> supported;
#if LIBAVCODEC_VERSION_INT >= AV_VERSION_INT(61, 13, 100)
    const void* configs = nullptr;
    int numConfigs = 0;
    if (avcodec_get_supported_config(ctx, codec, AV_CODEC_CONFIG_SAMPLE_FORMAT, 0,
                                     &configs, &numConfigs) >= 0 &&
        configs != nullptr && numConfigs > 0) {
        const auto* fmts = static_cast<const AVSampleFormat*>(configs);
        supported.assign(fmts, fmts + numConfigs);
    }
#else
    (void)ctx;
    if (codec->sample_fmts != nullptr) {
        for (const AVSampleFormat* p = codec->sample_fmts; *p != AV_SAMPLE_FMT_NONE; ++p) {
            supported.push_back(*p);
        }
    }
#endif

    // Prefer S16 -> FLT -> FLTP -> S16P -> first supported
    const AVSampleFormat preferred[] = {
        AV_SAMPLE_FMT_S16,
        AV_SAMPLE_FMT_FLT,
        AV_SAMPLE_FMT_FLTP,
        AV_SAMPLE_FMT_S16P,
    };
    for (AVSampleFormat p : preferred) {
        if (std::find(supported.begin(), supported.end(), p) != supported.end()) {
            return p;
        }
    }
    return supported.empty() ? AV_SAMPLE_FMT_S16 : supported.front();
}

const AVCodec* findPreferredAudioEncoder(const AudioEncoderConfig& cfg) {
    if (!cfg.preferredEncoderName.empty()) {
        return avcodec_find_encoder_by_name(cfg.preferredEncoderName.c_str());
    }
    if (cfg.codec == AudioCodec::Opus) {
        if (const AVCodec* c = avcodec_find_encoder_by_name("libopus"); c != nullptr) {
            return c;
        }
    }
    return avcodec_find_encoder(toAvAudioCodecId(cfg.codec));
}

const AVCodec* findPreferredAudioDecoder(const AudioDecoderConfig& cfg) {
    if (!cfg.preferredDecoderName.empty()) {
        return avcodec_find_decoder_by_name(cfg.preferredDecoderName.c_str());
    }
    if (cfg.codec == AudioCodec::Opus) {
        if (const AVCodec* c = avcodec_find_decoder_by_name("libopus"); c != nullptr) {
            return c;
        }
    }
    return avcodec_find_decoder(toAvAudioCodecId(cfg.codec));
}

} // namespace

// ===========================================================================
// AudioEncoder
// ===========================================================================
struct AudioEncoder::Impl {
    AudioEncoderConfig config{};
    CodecCtxPtr ctx{};
    FramePtr frame{};
    PacketPtr packet{};
    FifoPtr fifo{};
    SwrPtr swr{};
    AVSampleFormat swrInFmt{AV_SAMPLE_FMT_NONE};
    int32_t swrInRate{0};
    int32_t swrInChannels{0};
    int32_t frameSamples{960};
    int64_t nextPts{0};
    bool hasPtsBase{false};
    std::string activeName{};

    void reset() noexcept {
        ctx.reset();
        frame.reset();
        packet.reset();
        fifo.reset();
        swr.reset();
        swrInFmt = AV_SAMPLE_FMT_NONE;
        swrInRate = 0;
        swrInChannels = 0;
        frameSamples = 960;
        nextPts = 0;
        hasPtsBase = false;
        activeName.clear();
    }

    Status ensureResampler(AVSampleFormat inFmt, int32_t inRate, int32_t inChannels) {
        if (swr && swrInFmt == inFmt && swrInRate == inRate && swrInChannels == inChannels) {
            return Status::Ok();
        }
        AVChannelLayout inLayout{};
        av_channel_layout_default(&inLayout, inChannels);

        SwrContext* rawSwr = nullptr;
        const int ret = swr_alloc_set_opts2(
            &rawSwr,
            &ctx->ch_layout,
            ctx->sample_fmt,
            ctx->sample_rate,
            &inLayout,
            inFmt,
            inRate,
            0,
            nullptr);
        av_channel_layout_uninit(&inLayout);
        if (ret < 0 || rawSwr == nullptr) {
            return Status::Error(ret, "swr_alloc_set_opts2 failed: " + ffErrorString(ret));
        }
        SwrPtr created(rawSwr);
        const int initRet = swr_init(created.get());
        if (initRet < 0) {
            return Status::Error(initRet, "swr_init failed: " + ffErrorString(initRet));
        }

        swr = std::move(created);
        swrInFmt = inFmt;
        swrInRate = inRate;
        swrInChannels = inChannels;
        return Status::Ok();
    }

    Status drainPackets(std::vector<EncodedAudioPacket>& outPackets) {
        while (true) {
            const int ret = avcodec_receive_packet(ctx.get(), packet.get());
            if (ret == AVERROR(EAGAIN) || ret == AVERROR_EOF) {
                return Status::Ok();
            }
            if (ret < 0) {
                return Status::Error(ret, "avcodec_receive_packet(audio) failed: " + ffErrorString(ret));
            }

            EncodedAudioPacket out{};
            out.codec = config.codec;
            out.pts = packet->pts;
            out.data.assign(packet->data, packet->data + packet->size);
            av_packet_unref(packet.get());

            if (!out.data.empty()) {
                outPackets.push_back(std::move(out));
            }
        }
    }

    Status encodeFifoFrames(std::vector<EncodedAudioPacket>& outPackets, bool flushPartial) {
        while (av_audio_fifo_size(fifo.get()) >= frameSamples ||
               (flushPartial && av_audio_fifo_size(fifo.get()) > 0)) {
            const int avail = av_audio_fifo_size(fifo.get());
            const int toRead = std::min(avail, frameSamples);
            const int outSamples = flushPartial && toRead < frameSamples ? frameSamples : toRead;

            frame->nb_samples = outSamples;
            frame->format = ctx->sample_fmt;
            frame->sample_rate = ctx->sample_rate;
            if (av_channel_layout_copy(&frame->ch_layout, &ctx->ch_layout) < 0) {
                return Status::Error(-1, "av_channel_layout_copy failed");
            }

            const int wrRet = av_frame_make_writable(frame.get());
            if (wrRet < 0) {
                return Status::Error(wrRet, "av_frame_make_writable(audio) failed");
            }

            if (outSamples > toRead) {
                av_samples_set_silence(frame->data, toRead, outSamples - toRead,
                                       ctx->ch_layout.nb_channels, ctx->sample_fmt);
            }

            const int readCount = av_audio_fifo_read(
                fifo.get(), reinterpret_cast<void**>(frame->data), toRead);
            if (readCount < toRead) {
                return Status::Error(-1, "av_audio_fifo_read underflow");
            }

            frame->pts = nextPts;
            nextPts += outSamples;

            const int sendRet = avcodec_send_frame(ctx.get(), frame.get());
            if (sendRet < 0) {
                return Status::Error(sendRet, "avcodec_send_frame(audio) failed: " + ffErrorString(sendRet));
            }
            Status st = drainPackets(outPackets);
            if (!st.ok()) {
                return st;
            }
        }
        return Status::Ok();
    }
};

AudioEncoder::AudioEncoder() : impl_(std::make_unique<Impl>()) {}
AudioEncoder::~AudioEncoder() = default;
AudioEncoder::AudioEncoder(AudioEncoder&&) noexcept = default;
AudioEncoder& AudioEncoder::operator=(AudioEncoder&&) noexcept = default;

Status AudioEncoder::open(const AudioEncoderConfig& config) {
    close();

    if (config.sampleRate <= 0 || config.channels <= 0 || config.channels > 2) {
        return Status::Error(-1, "AudioEncoder requires valid sampleRate and 1-2 channels");
    }
    const AVCodecID codecId = toAvAudioCodecId(config.codec);
    if (codecId == AV_CODEC_ID_NONE) {
        return Status::Error(-1, "Unsupported audio codec");
    }

    const AVCodec* codec = findPreferredAudioEncoder(config);
    if (codec == nullptr) {
        return Status::Error(-1, "FFmpeg audio encoder not found");
    }

    CodecCtxPtr c(avcodec_alloc_context3(codec));
    if (!c) {
        return Status::Error(-1, "Failed to allocate audio AVCodecContext");
    }

    c->codec_id = codec->id;
    c->codec_type = AVMEDIA_TYPE_AUDIO;
    c->sample_rate = config.sampleRate;
    av_channel_layout_default(&c->ch_layout, config.channels);
    c->sample_fmt = chooseEncoderSampleFmt(c.get(), codec);
    c->bit_rate = config.bitrateBps;
    c->time_base = AVRational{1, config.sampleRate};

    const std::string_view name = codec->name ? std::string_view(codec->name) : std::string_view{};
    if (name == "libopus") {
        av_opt_set(c->priv_data, "application", "voip", 0);
        if (config.frameDurationMs > 0) {
            av_opt_set(c->priv_data, "frame_duration", std::to_string(config.frameDurationMs).c_str(), 0);
        }
        av_opt_set(c->priv_data, "fec", config.enableFec ? "1" : "0", 0);
        if (config.enableFec) {
            av_opt_set(c->priv_data, "packet_loss", "5", 0);
        }
    } else if (name == "opus") {
        c->strict_std_compliance = FF_COMPLIANCE_EXPERIMENTAL;
    }

    const int ret = avcodec_open2(c.get(), codec, nullptr);
    if (ret < 0) {
        return Status::Error(ret, "avcodec_open2(" + std::string(name) + ") failed: " + ffErrorString(ret));
    }

    const int32_t fs = (c->frame_size > 0)
                           ? c->frame_size
                           : std::max(1, (config.sampleRate * std::max(1, config.frameDurationMs)) / 1000);

    FramePtr f(av_frame_alloc());
    PacketPtr p(av_packet_alloc());
    FifoPtr fifo(av_audio_fifo_alloc(c->sample_fmt, c->ch_layout.nb_channels, fs * 4));
    if (!f || !p || !fifo) {
        return Status::Error(-1, "Failed to allocate audio encoder buffers");
    }

    f->nb_samples = fs;
    f->format = c->sample_fmt;
    f->sample_rate = c->sample_rate;
    av_channel_layout_copy(&f->ch_layout, &c->ch_layout);
    const int bufRet = av_frame_get_buffer(f.get(), 0);
    if (bufRet < 0) {
        return Status::Error(bufRet, "av_frame_get_buffer(audio) failed: " + ffErrorString(bufRet));
    }

    impl_->ctx = std::move(c);
    impl_->frame = std::move(f);
    impl_->packet = std::move(p);
    impl_->fifo = std::move(fifo);
    impl_->config = config;
    impl_->frameSamples = fs;
    impl_->activeName = std::string(name);
    impl_->nextPts = 0;
    impl_->hasPtsBase = false;
    return Status::Ok();
}

void AudioEncoder::close() noexcept {
    if (impl_) {
        impl_->reset();
    }
}

bool AudioEncoder::isOpen() const noexcept {
    return impl_ && impl_->ctx != nullptr;
}

std::string_view AudioEncoder::activeCodecName() const noexcept {
    return impl_ ? std::string_view(impl_->activeName) : std::string_view{};
}

int32_t AudioEncoder::frameSamples() const noexcept {
    return impl_ ? impl_->frameSamples : 0;
}

const AudioEncoderConfig& AudioEncoder::config() const noexcept {
    static const AudioEncoderConfig kEmpty{};
    return impl_ ? impl_->config : kEmpty;
}

Status AudioEncoder::encode(const RawAudioFrameView& pcm,
                            std::vector<EncodedAudioPacket>& outPackets) {
    if (!isOpen()) {
        return Status::Error(-1, "AudioEncoder is not open");
    }
    if (!pcm.isValid()) {
        return Status::Error(-1, "Invalid input RawAudioFrameView");
    }

    const AVSampleFormat inFmt = toAvSampleFmt(pcm.format);
    if (inFmt == AV_SAMPLE_FMT_NONE) {
        return Status::Error(-1, "Unsupported input AudioSampleFormat");
    }

    if (!impl_->hasPtsBase) {
        impl_->nextPts = pcm.pts;
        impl_->hasPtsBase = true;
    }

    Status swrSt = impl_->ensureResampler(inFmt, pcm.sampleRate, pcm.channels);
    if (!swrSt.ok()) {
        return swrSt;
    }

    const int64_t delay = swr_get_delay(impl_->swr.get(), pcm.sampleRate);
    const int maxOutSamples = static_cast<int>(
        av_rescale_rnd(delay + pcm.samplesPerChannel, impl_->ctx->sample_rate, pcm.sampleRate, AV_ROUND_UP));

    uint8_t** convertedData = nullptr;
    int convertedLinesize = 0;
    const int allocRet = av_samples_alloc_array_and_samples(
        &convertedData,
        &convertedLinesize,
        impl_->ctx->ch_layout.nb_channels,
        std::max(1, maxOutSamples),
        impl_->ctx->sample_fmt,
        0);
    if (allocRet < 0) {
        return Status::Error(allocRet, "av_samples_alloc_array_and_samples failed");
    }

    const uint8_t* inPlanes[4] = {pcm.data[0], pcm.data[1], pcm.data[2], pcm.data[3]};
    const int outCount = swr_convert(
        impl_->swr.get(),
        convertedData,
        std::max(1, maxOutSamples),
        inPlanes,
        pcm.samplesPerChannel);

    Status st = Status::Ok();
    if (outCount < 0) {
        st = Status::Error(outCount, "swr_convert failed: " + ffErrorString(outCount));
    } else if (outCount > 0) {
        const int needed = av_audio_fifo_size(impl_->fifo.get()) + outCount;
        if (av_audio_fifo_realloc(impl_->fifo.get(), needed) < 0) {
            st = Status::Error(-1, "av_audio_fifo_realloc failed");
        } else if (av_audio_fifo_write(impl_->fifo.get(),
                                       reinterpret_cast<void**>(convertedData),
                                       outCount) < outCount) {
            st = Status::Error(-1, "av_audio_fifo_write failed");
        }
    }

    if (convertedData != nullptr) {
        av_freep(&convertedData[0]);
        av_freep(&convertedData);
    }

    if (!st.ok()) {
        return st;
    }
    return impl_->encodeFifoFrames(outPackets, /*flushPartial=*/false);
}

Status AudioEncoder::flush(std::vector<EncodedAudioPacket>& outPackets) {
    if (!isOpen()) {
        return Status::Error(-1, "AudioEncoder is not open");
    }
    Status st = impl_->encodeFifoFrames(outPackets, /*flushPartial=*/true);
    if (!st.ok()) {
        return st;
    }
    const int ret = avcodec_send_frame(impl_->ctx.get(), nullptr);
    if (ret < 0 && ret != AVERROR_EOF) {
        return Status::Error(ret, "avcodec_send_frame(audio flush) failed: " + ffErrorString(ret));
    }
    return impl_->drainPackets(outPackets);
}

// ===========================================================================
// AudioDecoder
// ===========================================================================
struct AudioDecoder::Impl {
    AudioDecoderConfig config{};
    CodecCtxPtr ctx{};
    FramePtr frame{};
    PacketPtr packet{};
    SwrPtr swr{};
    AVSampleFormat swrInFmt{AV_SAMPLE_FMT_NONE};
    int32_t swrInRate{0};
    int32_t swrInChannels{0};
    std::string activeName{};

    void reset() noexcept {
        ctx.reset();
        frame.reset();
        packet.reset();
        swr.reset();
        swrInFmt = AV_SAMPLE_FMT_NONE;
        swrInRate = 0;
        swrInChannels = 0;
        activeName.clear();
    }

    Status ensureResampler(const AVFrame* avf) {
        const auto inFmt = static_cast<AVSampleFormat>(avf->format);
        const int32_t inRate = avf->sample_rate > 0 ? avf->sample_rate : config.outputSampleRate;
        const int32_t inChannels = avf->ch_layout.nb_channels > 0 ? avf->ch_layout.nb_channels : config.outputChannels;

        if (swr && swrInFmt == inFmt && swrInRate == inRate && swrInChannels == inChannels) {
            return Status::Ok();
        }

        AVChannelLayout outLayout{};
        av_channel_layout_default(&outLayout, config.outputChannels);

        AVChannelLayout inLayout{};
        if (avf->ch_layout.nb_channels > 0) {
            av_channel_layout_copy(&inLayout, &avf->ch_layout);
        } else {
            av_channel_layout_default(&inLayout, inChannels);
        }

        SwrContext* rawSwr = nullptr;
        const int ret = swr_alloc_set_opts2(
            &rawSwr,
            &outLayout,
            toAvSampleFmt(config.outputFormat),
            config.outputSampleRate,
            &inLayout,
            inFmt,
            inRate,
            0,
            nullptr);
        av_channel_layout_uninit(&outLayout);
        av_channel_layout_uninit(&inLayout);
        if (ret < 0 || rawSwr == nullptr) {
            return Status::Error(ret, "swr_alloc_set_opts2(decoder) failed: " + ffErrorString(ret));
        }

        SwrPtr created(rawSwr);
        const int initRet = swr_init(created.get());
        if (initRet < 0) {
            return Status::Error(initRet, "swr_init(decoder) failed: " + ffErrorString(initRet));
        }

        swr = std::move(created);
        swrInFmt = inFmt;
        swrInRate = inRate;
        swrInChannels = inChannels;
        return Status::Ok();
    }

    Status drainFrames(std::vector<RawAudioFrame>& outFrames) {
        while (true) {
            const int ret = avcodec_receive_frame(ctx.get(), frame.get());
            if (ret == AVERROR(EAGAIN) || ret == AVERROR_EOF) {
                return Status::Ok();
            }
            if (ret < 0) {
                return Status::Error(ret, "avcodec_receive_frame(audio) failed: " + ffErrorString(ret));
            }

            Status swrSt = ensureResampler(frame.get());
            if (!swrSt.ok()) {
                av_frame_unref(frame.get());
                return swrSt;
            }

            const int32_t inRate = frame->sample_rate > 0 ? frame->sample_rate : config.outputSampleRate;
            const int64_t delay = swr_get_delay(swr.get(), inRate);
            const int maxOut = static_cast<int>(
                av_rescale_rnd(delay + frame->nb_samples, config.outputSampleRate, inRate, AV_ROUND_UP));

            RawAudioFrame raw = RawAudioFrame::create(
                config.outputFormat, config.outputSampleRate, config.outputChannels,
                std::max(1, maxOut), frame->pts);
            if (raw.empty()) {
                av_frame_unref(frame.get());
                return Status::Error(-1, "Failed to allocate output RawAudioFrame");
            }

            uint8_t* outPlanes[1] = {raw.mutableBytes().data()};
            const int outSamples = swr_convert(
                swr.get(),
                outPlanes,
                maxOut,
                const_cast<const uint8_t**>(frame->extended_data),
                frame->nb_samples);
            const int64_t framePts = frame->pts;
            av_frame_unref(frame.get());

            if (outSamples < 0) {
                return Status::Error(outSamples, "swr_convert(decoder) failed: " + ffErrorString(outSamples));
            }
            if (outSamples > 0) {
                if (outSamples != maxOut) {
                    RawAudioFrame trimmed = RawAudioFrame::create(
                        config.outputFormat, config.outputSampleRate, config.outputChannels,
                        outSamples, framePts);
                    std::memcpy(trimmed.mutableBytes().data(), raw.bytes().data(),
                                trimmed.bytes().size());
                    outFrames.push_back(std::move(trimmed));
                } else {
                    outFrames.push_back(std::move(raw));
                }
            }
        }
    }
};

AudioDecoder::AudioDecoder() : impl_(std::make_unique<Impl>()) {}
AudioDecoder::~AudioDecoder() = default;
AudioDecoder::AudioDecoder(AudioDecoder&&) noexcept = default;
AudioDecoder& AudioDecoder::operator=(AudioDecoder&&) noexcept = default;

Status AudioDecoder::open(const AudioDecoderConfig& config) {
    close();

    if (config.outputSampleRate <= 0 || config.outputChannels <= 0 || config.outputChannels > 2) {
        return Status::Error(-1, "AudioDecoder requires valid outputSampleRate and 1-2 channels");
    }
    if (isAudioPlanar(config.outputFormat) || toAvSampleFmt(config.outputFormat) == AV_SAMPLE_FMT_NONE) {
        return Status::Error(-1, "AudioDecoder outputFormat must be interleaved S16 or Float32");
    }

    const AVCodecID codecId = toAvAudioCodecId(config.codec);
    if (codecId == AV_CODEC_ID_NONE) {
        return Status::Error(-1, "Unsupported audio codec");
    }

    const AVCodec* codec = findPreferredAudioDecoder(config);
    if (codec == nullptr) {
        return Status::Error(-1, "FFmpeg audio decoder not found");
    }

    CodecCtxPtr c(avcodec_alloc_context3(codec));
    if (!c) {
        return Status::Error(-1, "Failed to allocate audio decoder AVCodecContext");
    }

    c->sample_rate = (config.codec == AudioCodec::Opus) ? 48000 : config.outputSampleRate;
    av_channel_layout_default(&c->ch_layout, config.outputChannels);

    const int ret = avcodec_open2(c.get(), codec, nullptr);
    if (ret < 0) {
        return Status::Error(ret, "avcodec_open2(audio decoder) failed: " + ffErrorString(ret));
    }

    FramePtr f(av_frame_alloc());
    PacketPtr p(av_packet_alloc());
    if (!f || !p) {
        return Status::Error(-1, "Failed to allocate audio decoder AVFrame/AVPacket");
    }

    impl_->ctx = std::move(c);
    impl_->frame = std::move(f);
    impl_->packet = std::move(p);
    impl_->config = config;
    impl_->activeName = codec->name ? codec->name : "";
    return Status::Ok();
}

void AudioDecoder::close() noexcept {
    if (impl_) {
        impl_->reset();
    }
}

bool AudioDecoder::isOpen() const noexcept {
    return impl_ && impl_->ctx != nullptr;
}

std::string_view AudioDecoder::activeCodecName() const noexcept {
    return impl_ ? std::string_view(impl_->activeName) : std::string_view{};
}

const AudioDecoderConfig& AudioDecoder::config() const noexcept {
    static const AudioDecoderConfig kEmpty{};
    return impl_ ? impl_->config : kEmpty;
}

Status AudioDecoder::decode(const AudioFrameView& packet,
                            std::vector<RawAudioFrame>& outFrames) {
    if (!isOpen()) {
        return Status::Error(-1, "AudioDecoder is not open");
    }
    if (packet.data.empty()) {
        return Status::Error(-1, "Empty audio packet");
    }

    av_packet_unref(impl_->packet.get());
    const int allocRet = av_new_packet(impl_->packet.get(), static_cast<int>(packet.data.size()));
    if (allocRet < 0) {
        return Status::Error(allocRet, "av_new_packet(audio) failed");
    }
    std::memcpy(impl_->packet->data, packet.data.data(), packet.data.size());
    impl_->packet->pts = packet.pts;
    impl_->packet->dts = packet.pts;

    const int sendRet = avcodec_send_packet(impl_->ctx.get(), impl_->packet.get());
    av_packet_unref(impl_->packet.get());
    if (sendRet < 0) {
        return Status::Error(sendRet, "avcodec_send_packet(audio) failed: " + ffErrorString(sendRet));
    }
    return impl_->drainFrames(outFrames);
}

Status AudioDecoder::flush(std::vector<RawAudioFrame>& outFrames) {
    if (!isOpen()) {
        return Status::Error(-1, "AudioDecoder is not open");
    }
    const int ret = avcodec_send_packet(impl_->ctx.get(), nullptr);
    if (ret < 0 && ret != AVERROR_EOF) {
        return Status::Error(ret, "avcodec_send_packet(audio flush) failed: " + ffErrorString(ret));
    }
    return impl_->drainFrames(outFrames);
}

} // namespace fluxrtc
