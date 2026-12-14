//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#include <fluxrtc/video_codec.hpp>

#include <fluxrtc/annexb.hpp>
#include <fluxrtc/video_converter.hpp>

#if defined(_WIN32)
#include "WinD3D11Context.hpp"
#include "WinMfEncoder.hpp"
#endif

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/error.h>
#include <libavutil/hwcontext.h>
#if defined(_WIN32)
#include <libavutil/hwcontext_d3d11va.h>
#endif
#include <libavutil/imgutils.h>
#include <libavutil/opt.h>
#include <libavutil/pixfmt.h>
#include <libswscale/swscale.h>
}

#include <algorithm>
#include <atomic>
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
struct SwsContextDeleter {
    void operator()(SwsContext* s) const noexcept {
        sws_freeContext(s);
    }
};

using CodecCtxPtr = std::unique_ptr<AVCodecContext, AVCodecContextDeleter>;
using FramePtr    = std::unique_ptr<AVFrame, AVFrameDeleter>;
using PacketPtr   = std::unique_ptr<AVPacket, AVPacketDeleter>;
using SwsPtr      = std::unique_ptr<SwsContext, SwsContextDeleter>;

std::string ffErrorString(int errnum) {
    char buf[AV_ERROR_MAX_STRING_SIZE]{};
    av_strerror(errnum, buf, sizeof(buf));
    return std::string(buf);
}

AVCodecID toAvVideoCodecId(VideoCodec codec) noexcept {
    switch (codec) {
        case VideoCodec::H264: return AV_CODEC_ID_H264;
        case VideoCodec::H265: return AV_CODEC_ID_HEVC;
        case VideoCodec::VP8:  return AV_CODEC_ID_VP8;
        case VideoCodec::VP9:  return AV_CODEC_ID_VP9;
        case VideoCodec::AV1:  return AV_CODEC_ID_AV1;
        default:               return AV_CODEC_ID_NONE;
    }
}

bool isHardwareEncoderName(std::string_view name) noexcept {
    return name.find("_videotoolbox") != std::string_view::npos ||
           name.find("_nvenc") != std::string_view::npos ||
           name.find("_qsv") != std::string_view::npos ||
           name.find("_amf") != std::string_view::npos ||
           name.find("_mf") != std::string_view::npos ||
           name.find("_vaapi") != std::string_view::npos ||
           name.find("_mediacodec") != std::string_view::npos;
}

std::vector<std::string> candidateEncoderNames(VideoCodec codec, bool preferHardware) {
    std::vector<std::string> hw;
    std::vector<std::string> sw;

    if (codec == VideoCodec::H264) {
        hw = {
            "h264_videotoolbox",
            "h264_nvenc",
            "h264_qsv",
            "h264_amf",
            "h264_mf",
            "h264_mediacodec",
            "h264_vaapi",
        };
        sw = {
            "libx264",
        };
    } else if (codec == VideoCodec::H265) {
        hw = {
            "hevc_videotoolbox",
            "hevc_nvenc",
            "hevc_qsv",
            "hevc_amf",
            "hevc_mf",
            "hevc_mediacodec",
            "hevc_vaapi",
        };
        sw = {
            "libx265",
        };
    }

    std::vector<std::string> list;
    if (preferHardware) {
        list.insert(list.end(), hw.begin(), hw.end());
        list.insert(list.end(), sw.begin(), sw.end());
    } else {
        list.insert(list.end(), sw.begin(), sw.end());
        list.insert(list.end(), hw.begin(), hw.end());
    }
    return list;
}

AVPixelFormat chooseEncoderPixFmt(const AVCodecContext* ctx, const AVCodec* codec, bool isHw) noexcept {
    bool supportsI420 = false;
    bool supportsNv12 = false;

#if LIBAVCODEC_VERSION_INT >= AV_VERSION_INT(61, 13, 100)
    const void* configs = nullptr;
    int numConfigs = 0;
    if (avcodec_get_supported_config(ctx, codec, AV_CODEC_CONFIG_PIX_FORMAT, 0,
                                     &configs, &numConfigs) >= 0 &&
        configs != nullptr && numConfigs > 0) {
        const auto* fmts = static_cast<const AVPixelFormat*>(configs);
        for (int i = 0; i < numConfigs; ++i) {
            if (fmts[i] == AV_PIX_FMT_YUV420P) supportsI420 = true;
            if (fmts[i] == AV_PIX_FMT_NV12) supportsNv12 = true;
        }
    }
#else
    (void)ctx;
    if (codec->pix_fmts != nullptr) {
        for (const AVPixelFormat* p = codec->pix_fmts; *p != AV_PIX_FMT_NONE; ++p) {
            if (*p == AV_PIX_FMT_YUV420P) supportsI420 = true;
            if (*p == AV_PIX_FMT_NV12) supportsNv12 = true;
        }
    }
#endif

    if (isHw) {
        if (supportsNv12) return AV_PIX_FMT_NV12;
        if (supportsI420) return AV_PIX_FMT_YUV420P;
    } else {
        if (supportsI420) return AV_PIX_FMT_YUV420P;
        if (supportsNv12) return AV_PIX_FMT_NV12;
    }
    return AV_PIX_FMT_YUV420P;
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

AVPixelFormat toAvPixFmt(PixelFormat fmt) noexcept {
    switch (fmt) {
        case PixelFormat::I420:  return AV_PIX_FMT_YUV420P;
        case PixelFormat::NV12:  return AV_PIX_FMT_NV12;
        case PixelFormat::NV21:  return AV_PIX_FMT_NV21;
        case PixelFormat::YUY2:  return AV_PIX_FMT_YUYV422;
        case PixelFormat::RGB24: return AV_PIX_FMT_RGB24;
        case PixelFormat::BGR24: return AV_PIX_FMT_BGR24;
        case PixelFormat::RGBA:  return AV_PIX_FMT_RGBA;
        case PixelFormat::BGRA:  return AV_PIX_FMT_BGRA;
        case PixelFormat::ARGB:  return AV_PIX_FMT_ARGB;
        case PixelFormat::YV12:
        case PixelFormat::Unknown:
        default:                 return AV_PIX_FMT_NONE;
    }
}

void appendNalu4(std::vector<uint8_t>& out, const uint8_t* payload, size_t size) {
    if (payload == nullptr || size == 0) {
        return;
    }
    static constexpr uint8_t kStartCode[4] = {0x00, 0x00, 0x00, 0x01};
    out.insert(out.end(), kStartCode, kStartCode + 4);
    out.insert(out.end(), payload, payload + size);
}

bool startsWithAnnexB(const uint8_t* data, size_t size) noexcept {
    if (size >= 4 && data[0] == 0 && data[1] == 0 && data[2] == 0 && data[3] == 1) {
        return true;
    }
    if (size >= 3 && data[0] == 0 && data[1] == 0 && data[2] == 1) {
        return true;
    }
    return false;
}

// Extracts Annex-B parameter sets from AVCodecContext extradata (supports both
// already-Annex-B extradata and AVCC/HVCC decoder configuration records).
std::vector<uint8_t> extractAnnexBExtradata(const uint8_t* extra, int extraSize, VideoCodec codec) {
    if (extra == nullptr || extraSize <= 0) {
        return {};
    }
    const size_t sz = static_cast<size_t>(extraSize);
    if (startsWithAnnexB(extra, sz)) {
        return fluxrtc::normalizeAnnexB4({extra, sz});
    }

    std::vector<uint8_t> out;
    if (codec == VideoCodec::H264 && sz >= 7 && extra[0] == 1) {
        // AVCDecoderConfigurationRecord
        size_t pos = 5;
        const uint8_t numSps = extra[pos++] & 0x1F;
        for (uint8_t i = 0; i < numSps && pos + 2 <= sz; ++i) {
            const uint16_t len = static_cast<uint16_t>((extra[pos] << 8) | extra[pos + 1]);
            pos += 2;
            if (pos + len > sz) break;
            appendNalu4(out, extra + pos, len);
            pos += len;
        }
        if (pos < sz) {
            const uint8_t numPps = extra[pos++];
            for (uint8_t i = 0; i < numPps && pos + 2 <= sz; ++i) {
                const uint16_t len = static_cast<uint16_t>((extra[pos] << 8) | extra[pos + 1]);
                pos += 2;
                if (pos + len > sz) break;
                appendNalu4(out, extra + pos, len);
                pos += len;
            }
        }
    } else if (codec == VideoCodec::H265 && sz >= 23 && extra[0] == 1) {
        // HEVCDecoderConfigurationRecord
        size_t pos = 22;
        const uint8_t numArrays = extra[pos++];
        for (uint8_t a = 0; a < numArrays && pos + 3 <= sz; ++a) {
            pos += 1; // array_completeness + NAL_unit_type
            const uint16_t numNalus = static_cast<uint16_t>((extra[pos] << 8) | extra[pos + 1]);
            pos += 2;
            for (uint16_t n = 0; n < numNalus && pos + 2 <= sz; ++n) {
                const uint16_t len = static_cast<uint16_t>((extra[pos] << 8) | extra[pos + 1]);
                pos += 2;
                if (pos + len > sz) break;
                appendNalu4(out, extra + pos, len);
                pos += len;
            }
        }
    }
    return out;
}

// Converts length-prefixed AVCC/HVCC packet to 4-byte Annex-B if needed, or
// normalizes existing Annex-B packet to 4-byte start codes.
std::vector<uint8_t> packetToAnnexB4(const uint8_t* data, size_t size) {
    if (data == nullptr || size == 0) {
        return {};
    }
    if (startsWithAnnexB(data, size)) {
        std::vector<uint8_t> normalized = fluxrtc::normalizeAnnexB4({data, size});
        return normalized.empty() ? std::vector<uint8_t>(data, data + size) : normalized;
    }

    // Attempt 4-byte big-endian length-prefixed AVCC/HVCC conversion
    std::vector<uint8_t> out;
    out.reserve(size + 16);
    size_t pos = 0;
    while (pos + 4 <= size) {
        const uint32_t naluLen =
            (static_cast<uint32_t>(data[pos]) << 24) |
            (static_cast<uint32_t>(data[pos + 1]) << 16) |
            (static_cast<uint32_t>(data[pos + 2]) << 8) |
            static_cast<uint32_t>(data[pos + 3]);
        pos += 4;
        if (naluLen == 0 || pos + naluLen > size) {
            out.clear();
            break;
        }
        appendNalu4(out, data + pos, naluLen);
        pos += naluLen;
    }
    if (!out.empty() && pos == size) {
        return out;
    }
    return std::vector<uint8_t>(data, data + size);
}

bool hasParameterSets(std::span<const uint8_t> annexB, VideoCodec codec) {
    return extractParameterSets(codec, annexB).ready(codec);
}

bool isKeyframeByNalu(std::span<const uint8_t> annexB, VideoCodec codec) {
    for (const auto& n : AnnexBScanner(annexB)) {
        if (n.isKeyframe(codec)) {
            return true;
        }
    }
    return false;
}

void configureEncoderPrivateOptions(AVCodecContext* ctx, std::string_view name, const VideoEncoderConfig& cfg) {
    if (name.find("_videotoolbox") != std::string_view::npos) {
        if (cfg.lowLatency) {
            av_opt_set(ctx->priv_data, "realtime", "1", 0);
        }
        av_opt_set(ctx->priv_data, "allow_sw", "1", 0);
    } else if (name == "libopenh264") {
        av_opt_set(ctx->priv_data, "allow_skip_frames", "0", 0);
    } else if (name == "libx264") {
        av_opt_set(ctx->priv_data, "preset", cfg.lowLatency ? "ultrafast" : "veryfast", 0);
        if (cfg.lowLatency) {
            av_opt_set(ctx->priv_data, "tune", "zerolatency", 0);
        }
    } else if (name == "libx265") {
        av_opt_set(ctx->priv_data, "preset", cfg.lowLatency ? "ultrafast" : "veryfast", 0);
        if (cfg.lowLatency) {
            av_opt_set(ctx->priv_data, "tune", "zerolatency", 0);
        }
        av_opt_set(ctx->priv_data, "x265-params", "repeat-headers=1", 0);
    } else if (name.find("_nvenc") != std::string_view::npos) {
        av_opt_set(ctx->priv_data, "preset", "p1", 0);
        if (cfg.lowLatency) {
            av_opt_set(ctx->priv_data, "tune", "ull", 0);
            av_opt_set(ctx->priv_data, "zerolatency", "1", 0);
        }
    } else if (name.find("_mf") != std::string_view::npos) {
        if (cfg.lowLatency) {
            av_opt_set(ctx->priv_data, "scenario", "live_streaming", 0);
        }
    }
}

} // namespace

// ===========================================================================
// VideoEncoder
// ===========================================================================
struct VideoEncoder::Impl {
    VideoEncoderConfig config{};
    CodecCtxPtr ctx{};
    FramePtr frame{};
    PacketPtr packet{};
#if defined(_WIN32)
    std::unique_ptr<detail::WinMfVideoEncoder> winMf{};
    RawVideoFrame gpuReadbackScratch{};
#endif
    std::string activeName{};
    bool hardwareAccelerated{false};
    AVPixelFormat inputAvFmt{AV_PIX_FMT_YUV420P};
    PixelFormat inputFluxFmt{PixelFormat::I420};
    std::vector<uint8_t> extradataAnnexB{};
    std::atomic<bool> forceKeyframe{false};
    int64_t nextAutoPts{0};

    void reset() noexcept {
#if defined(_WIN32)
        if (winMf) {
            winMf->close();
            winMf.reset();
        }
        gpuReadbackScratch.reset();
#endif
        ctx.reset();
        frame.reset();
        packet.reset();
        activeName.clear();
        hardwareAccelerated = false;
        extradataAnnexB.clear();
        forceKeyframe.store(false, std::memory_order_relaxed);
        nextAutoPts = 0;
    }

    Status tryOpenCodec(const AVCodec* codec, const VideoEncoderConfig& cfg) {
        if (codec == nullptr) {
            return Status::Error(-1, "Encoder codec is null");
        }
        CodecCtxPtr c(avcodec_alloc_context3(codec));
        if (!c) {
            return Status::Error(-1, "Failed to allocate AVCodecContext");
        }

        const std::string_view name = codec->name ? std::string_view(codec->name) : std::string_view{};
        const bool isHw = isHardwareEncoderName(name);
        const AVPixelFormat pixFmt = chooseEncoderPixFmt(c.get(), codec, isHw);

        c->codec_id = codec->id;
        c->codec_type = AVMEDIA_TYPE_VIDEO;
        c->width = cfg.width;
        c->height = cfg.height;
        c->pix_fmt = pixFmt;
        c->color_range = AVCOL_RANGE_MPEG;
        c->time_base = AVRational{1, cfg.fps};
        c->framerate = AVRational{cfg.fps, 1};
        c->bit_rate = cfg.bitrateBps;
        c->rc_max_rate = cfg.bitrateBps;
        c->rc_buffer_size = cfg.bitrateBps;
        c->gop_size = cfg.gopSize > 0 ? cfg.gopSize : cfg.fps * 2;
        c->max_b_frames = cfg.lowLatency ? 0 : 2;
        c->thread_count = cfg.lowLatency ? 1 : 0;

        configureEncoderPrivateOptions(c.get(), name, cfg);

        const int ret = avcodec_open2(c.get(), codec, nullptr);
        if (ret < 0) {
            return Status::Error(ret, "avcodec_open2(" + std::string(name) + ") failed: " + ffErrorString(ret));
        }

        FramePtr f(av_frame_alloc());
        PacketPtr p(av_packet_alloc());
        if (!f || !p) {
            return Status::Error(-1, "Failed to allocate AVFrame/AVPacket");
        }

        f->format = pixFmt;
        f->width = cfg.width;
        f->height = cfg.height;
        f->color_range = AVCOL_RANGE_MPEG;
        const int bufRet = av_frame_get_buffer(f.get(), 32);
        if (bufRet < 0) {
            return Status::Error(bufRet, "av_frame_get_buffer failed: " + ffErrorString(bufRet));
        }

        ctx = std::move(c);
        frame = std::move(f);
        packet = std::move(p);
        config = cfg;
        activeName = std::string(name);
        hardwareAccelerated = isHw;
        inputAvFmt = pixFmt;
        inputFluxFmt = fromAvPixFmt(pixFmt);
        extradataAnnexB = extractAnnexBExtradata(ctx->extradata, ctx->extradata_size, cfg.codec);
        nextAutoPts = 0;
        forceKeyframe.store(false, std::memory_order_relaxed);
        return Status::Ok();
    }

    Status drainPackets(std::vector<EncodedVideoPacket>& outPackets) {
        while (true) {
            const int ret = avcodec_receive_packet(ctx.get(), packet.get());
            if (ret == AVERROR(EAGAIN) || ret == AVERROR_EOF) {
                return Status::Ok();
            }
            if (ret < 0) {
                return Status::Error(ret, "avcodec_receive_packet failed: " + ffErrorString(ret));
            }

            EncodedVideoPacket out{};
            out.codec = config.codec;
            out.pts = packet->pts;
            out.dts = packet->dts;

            if (config.codec == VideoCodec::H264 || config.codec == VideoCodec::H265) {
                std::vector<uint8_t> annexB = packetToAnnexB4(packet->data, static_cast<size_t>(packet->size));
                const bool key = ((packet->flags & AV_PKT_FLAG_KEY) != 0) ||
                                 isKeyframeByNalu(annexB, config.codec);
                out.isKeyframe = key;

                if (key && !extradataAnnexB.empty() && !hasParameterSets(annexB, config.codec)) {
                    out.data.reserve(extradataAnnexB.size() + annexB.size());
                    out.data.insert(out.data.end(), extradataAnnexB.begin(), extradataAnnexB.end());
                    out.data.insert(out.data.end(), annexB.begin(), annexB.end());
                } else {
                    out.data = std::move(annexB);
                }
            } else {
                out.isKeyframe = (packet->flags & AV_PKT_FLAG_KEY) != 0;
                out.data.assign(packet->data, packet->data + packet->size);
            }

            av_packet_unref(packet.get());
            if (!out.data.empty()) {
                outPackets.push_back(std::move(out));
            }
        }
    }
};

VideoEncoder::VideoEncoder() : impl_(std::make_unique<Impl>()) {}
VideoEncoder::~VideoEncoder() = default;
VideoEncoder::VideoEncoder(VideoEncoder&&) noexcept = default;
VideoEncoder& VideoEncoder::operator=(VideoEncoder&&) noexcept = default;

Status VideoEncoder::open(const VideoEncoderConfig& config) {
    close();

    if (config.width <= 0 || config.height <= 0 || (config.width % 2) != 0 || (config.height % 2) != 0) {
        return Status::Error(-1, "VideoEncoder requires positive even width and height");
    }
    if (config.fps <= 0 || config.bitrateBps <= 0) {
        return Status::Error(-1, "VideoEncoder requires positive fps and bitrate");
    }
    const AVCodecID codecId = toAvVideoCodecId(config.codec);
    if (codecId == AV_CODEC_ID_NONE) {
        return Status::Error(-1, "Unsupported video codec");
    }

    // 1. Explicit user-requested encoder name
    if (!config.preferredEncoderName.empty()) {
        const AVCodec* codec = avcodec_find_encoder_by_name(config.preferredEncoderName.c_str());
        if (codec == nullptr) {
            return Status::Error(-1, "Requested FFmpeg encoder not found: " + config.preferredEncoderName);
        }
        return impl_->tryOpenCodec(codec, config);
    }

#if defined(_WIN32)
    // 1b. Native Windows Media Foundation D3D11 zero-copy hardware encoder
    if (config.preferHardware &&
        (config.codec == VideoCodec::H264 || config.codec == VideoCodec::H265)) {
        auto mf = std::make_unique<detail::WinMfVideoEncoder>();
        if (mf->open(config).ok()) {
            impl_->config = config;
            impl_->activeName = std::string(mf->activeCodecName());
            impl_->hardwareAccelerated = true;
            impl_->winMf = std::move(mf);
            return Status::Ok();
        }
    }
#endif

    // 2. Ordered hardware/software candidate list with automatic fallback
    std::string lastError = "No available FFmpeg video encoder found";
    const auto candidates = candidateEncoderNames(config.codec, config.preferHardware);
    for (const auto& name : candidates) {
        const AVCodec* codec = avcodec_find_encoder_by_name(name.c_str());
        if (codec == nullptr) {
            continue;
        }
        Status st = impl_->tryOpenCodec(codec, config);
        if (st.ok()) {
            return st;
        }
        lastError = st.message;
    }

    // 3. Final fallback: FFmpeg default encoder for codecId
    if (const AVCodec* fallback = avcodec_find_encoder(codecId); fallback != nullptr) {
        Status st = impl_->tryOpenCodec(fallback, config);
        if (st.ok()) {
            return st;
        }
        lastError = st.message;
    }

    return Status::Error(-1, lastError);
}

void VideoEncoder::close() noexcept {
    if (impl_) {
        impl_->reset();
    }
}

bool VideoEncoder::isOpen() const noexcept {
#if defined(_WIN32)
    if (impl_ && impl_->winMf && impl_->winMf->isOpen()) {
        return true;
    }
#endif
    return impl_ && impl_->ctx != nullptr;
}

std::string_view VideoEncoder::activeCodecName() const noexcept {
    return impl_ ? std::string_view(impl_->activeName) : std::string_view{};
}

bool VideoEncoder::isHardwareAccelerated() const noexcept {
    return impl_ && impl_->hardwareAccelerated;
}

const VideoEncoderConfig& VideoEncoder::config() const noexcept {
    static const VideoEncoderConfig kEmpty{};
    return impl_ ? impl_->config : kEmpty;
}

void VideoEncoder::requestKeyframe() noexcept {
    if (impl_) {
#if defined(_WIN32)
        if (impl_->winMf) {
            impl_->winMf->requestKeyframe();
        }
#endif
        impl_->forceKeyframe.store(true, std::memory_order_relaxed);
    }
}

Status VideoEncoder::setBitrate(int32_t bitrateBps) {
    if (!isOpen()) {
        return Status::Error(-1, "VideoEncoder is not open");
    }
    if (bitrateBps <= 0) {
        return Status::Error(-1, "Bitrate must be positive");
    }
    impl_->config.bitrateBps = bitrateBps;
#if defined(_WIN32)
    if (impl_->winMf && impl_->winMf->isOpen()) {
        return impl_->winMf->setBitrate(bitrateBps);
    }
#endif
    impl_->ctx->bit_rate = bitrateBps;
    impl_->ctx->rc_max_rate = bitrateBps;
    impl_->ctx->rc_buffer_size = bitrateBps;
    return Status::Ok();
}

Status VideoEncoder::encode(const RawVideoFrameView& input,
                            std::vector<EncodedVideoPacket>& outPackets) {
    if (!isOpen()) {
        return Status::Error(-1, "VideoEncoder is not open");
    }
    if (!input.isValid()) {
        return Status::Error(-1, "Invalid input RawVideoFrameView");
    }

#if defined(_WIN32)
    if (impl_->winMf && impl_->winMf->isOpen()) {
        RawVideoFrameView mfView = input;
        if (mfView.pts == 0 && impl_->nextAutoPts != 0) {
            mfView.pts = impl_->nextAutoPts * (1'000'000LL / std::max(1, impl_->config.fps));
        }
        ++impl_->nextAutoPts;
        return impl_->winMf->encode(mfView, outPackets);
    }

    // Transparent GPU -> CPU fallback when FFmpeg software/non-zero-copy encoder receives a GPU frame
    RawVideoFrameView cpuInput = input;
    if (input.isGpu()) {
        if (auto st = detail::downloadD3D11TextureToCpu(
                input.gpu, input.width, input.height, impl_->inputFluxFmt, impl_->gpuReadbackScratch); !st) {
            return st;
        }
        impl_->gpuReadbackScratch.setPts(input.pts);
        cpuInput = impl_->gpuReadbackScratch.view();
    }
#else
    const RawVideoFrameView& cpuInput = input;
    if (cpuInput.isGpu()) {
        return Status::Error(-1, "GPU zero-copy frame encoding is not supported by the active encoder");
    }
#endif

    const int wrRet = av_frame_make_writable(impl_->frame.get());
    if (wrRet < 0) {
        return Status::Error(wrRet, "av_frame_make_writable failed: " + ffErrorString(wrRet));
    }

    MutableRawVideoFrameView dstView{};
    if (impl_->inputFluxFmt == PixelFormat::NV12) {
        dstView = MutableRawVideoFrameView::fromNV12(
            impl_->frame->data[0], impl_->frame->linesize[0],
            impl_->frame->data[1], impl_->frame->linesize[1],
            impl_->config.width, impl_->config.height, cpuInput.pts);
    } else {
        dstView = MutableRawVideoFrameView::fromI420(
            impl_->frame->data[0], impl_->frame->linesize[0],
            impl_->frame->data[1], impl_->frame->linesize[1],
            impl_->frame->data[2], impl_->frame->linesize[2],
            impl_->config.width, impl_->config.height, cpuInput.pts);
    }

    Status convStatus = VideoConverter::convertAndScale(cpuInput, dstView, ScaleFilter::Bilinear);
    if (!convStatus.ok()) {
        return convStatus;
    }

    impl_->frame->pts = (cpuInput.pts != 0 || impl_->nextAutoPts == 0) ? cpuInput.pts : impl_->nextAutoPts;
    ++impl_->nextAutoPts;

    if (impl_->forceKeyframe.exchange(false, std::memory_order_relaxed)) {
        impl_->frame->pict_type = AV_PICTURE_TYPE_I;
        impl_->frame->flags |= AV_FRAME_FLAG_KEY;
    } else {
        impl_->frame->pict_type = AV_PICTURE_TYPE_NONE;
        impl_->frame->flags &= ~AV_FRAME_FLAG_KEY;
    }

    const int sendRet = avcodec_send_frame(impl_->ctx.get(), impl_->frame.get());
    if (sendRet < 0) {
        return Status::Error(sendRet, "avcodec_send_frame failed: " + ffErrorString(sendRet));
    }
    return impl_->drainPackets(outPackets);
}

Status VideoEncoder::flush(std::vector<EncodedVideoPacket>& outPackets) {
    if (!isOpen()) {
        return Status::Error(-1, "VideoEncoder is not open");
    }
#if defined(_WIN32)
    if (impl_->winMf && impl_->winMf->isOpen()) {
        return impl_->winMf->flush(outPackets);
    }
#endif
    const int ret = avcodec_send_frame(impl_->ctx.get(), nullptr);
    if (ret < 0 && ret != AVERROR_EOF) {
        return Status::Error(ret, "avcodec_send_frame(flush) failed: " + ffErrorString(ret));
    }
    return impl_->drainPackets(outPackets);
}

// ===========================================================================
// VideoDecoder
// ===========================================================================
struct VideoDecoder::Impl {
    VideoDecoderConfig config{};
    CodecCtxPtr ctx{};
    FramePtr frame{};
    FramePtr swFrame{};
    PacketPtr packet{};
    SwsPtr sws{};
    AVBufferRef* hwDeviceCtx{nullptr};
    AVPixelFormat hwPixFmt{AV_PIX_FMT_NONE};
    bool hardwareAccelerated{false};
    int32_t swsSrcW{0};
    int32_t swsSrcH{0};
    AVPixelFormat swsSrcFmt{AV_PIX_FMT_NONE};
    std::string activeName{};

    ~Impl() { reset(); }

    void reset() noexcept {
        ctx.reset();
        frame.reset();
        swFrame.reset();
        packet.reset();
        sws.reset();
        if (hwDeviceCtx) {
            av_buffer_unref(&hwDeviceCtx);
            hwDeviceCtx = nullptr;
        }
        hwPixFmt = AV_PIX_FMT_NONE;
        hardwareAccelerated = false;
        swsSrcW = 0;
        swsSrcH = 0;
        swsSrcFmt = AV_PIX_FMT_NONE;
        activeName.clear();
    }

    static AVPixelFormat selectHwFormat(AVCodecContext* avctx, const AVPixelFormat* pixFmts) {
        const auto* self = static_cast<const Impl*>(avctx->opaque);
        if (self && self->hwPixFmt != AV_PIX_FMT_NONE) {
            for (const AVPixelFormat* p = pixFmts; *p != AV_PIX_FMT_NONE; ++p) {
                if (*p == self->hwPixFmt) {
                    return *p;
                }
            }
        }
        // Fallback to first available software format
        for (const AVPixelFormat* p = pixFmts; *p != AV_PIX_FMT_NONE; ++p) {
            if (*p != AV_PIX_FMT_D3D11 && *p != AV_PIX_FMT_DXVA2_VLD && *p != AV_PIX_FMT_VIDEOTOOLBOX) {
                return *p;
            }
        }
        return pixFmts ? pixFmts[0] : AV_PIX_FMT_NONE;
    }

    Status convertDecodedFrame(const AVFrame* avf, RawVideoFrame& out) {
#if defined(_WIN32)
        if (avf->format == AV_PIX_FMT_D3D11) {
            // Hardware D3D11VA decode always outputs zero-copy GPU texture directly (no CPU readback).
            AVFrame* cloned = av_frame_clone(avf);
            if (!cloned) {
                return Status::Error(-1, "av_frame_clone failed for D3D11VA zero-copy frame");
            }
            std::shared_ptr<void> owner(cloned, [](void* p) {
                AVFrame* f = static_cast<AVFrame*>(p);
                av_frame_free(&f);
            });
            auto* tex = reinterpret_cast<ID3D11Texture2D*>(cloned->data[0]);
            const uint32_t slice = static_cast<uint32_t>(reinterpret_cast<intptr_t>(cloned->data[1]));
            auto* dev = detail::SharedD3D11Context::instance().device();
            auto gpuHandle = detail::makeD3D11GpuHandle(
                dev, tex, slice, PixelFormat::NV12, nullptr, std::move(owner));
            out = RawVideoFrame::fromGpu(std::move(gpuHandle), avf->width, avf->height, avf->pts);
            return Status::Ok();
        }
#endif
        const int32_t w = avf->width;
        const int32_t h = avf->height;
        const PixelFormat dstFmt = config.outputFormat;

        if (!out.allocate(dstFmt, w, h, avf->pts)) {
            return Status::Error(-1, "Failed to allocate output RawVideoFrame");
        }

        const PixelFormat srcFluxFmt = fromAvPixFmt(static_cast<AVPixelFormat>(avf->format));
        if (srcFluxFmt != PixelFormat::Unknown) {
            RawVideoFrameView srcView{};
            if (srcFluxFmt == PixelFormat::I420) {
                srcView = RawVideoFrameView::fromI420(
                    avf->data[0], avf->linesize[0],
                    avf->data[1], avf->linesize[1],
                    avf->data[2], avf->linesize[2],
                    w, h, avf->pts);
            } else if (srcFluxFmt == PixelFormat::NV12) {
                srcView = RawVideoFrameView::fromNV12(
                    avf->data[0], avf->linesize[0],
                    avf->data[1], avf->linesize[1],
                    w, h, avf->pts);
            } else if (srcFluxFmt == PixelFormat::NV21) {
                srcView = RawVideoFrameView::fromNV21(
                    avf->data[0], avf->linesize[0],
                    avf->data[1], avf->linesize[1],
                    w, h, avf->pts);
            } else {
                srcView = RawVideoFrameView::fromPacked(
                    srcFluxFmt, avf->data[0], avf->linesize[0], w, h, avf->pts);
            }
            return VideoConverter::convert(srcView, out.mutableView());
        }

        // Fallback via libswscale for exotic pixel formats (e.g. YUV422P/YUV444P/10-bit)
        const AVPixelFormat dstAvFmt = toAvPixFmt(dstFmt);
        const AVPixelFormat swsDstFmt = (dstAvFmt != AV_PIX_FMT_NONE) ? dstAvFmt : AV_PIX_FMT_YUV420P;
        if (!sws || swsSrcW != w || swsSrcH != h || swsSrcFmt != static_cast<AVPixelFormat>(avf->format)) {
            sws.reset(sws_getContext(
                w, h, static_cast<AVPixelFormat>(avf->format),
                w, h, swsDstFmt,
                SWS_BILINEAR, nullptr, nullptr, nullptr));
            if (!sws) {
                return Status::Error(-1, "sws_getContext failed for decoded frame");
            }
            swsSrcW = w;
            swsSrcH = h;
            swsSrcFmt = static_cast<AVPixelFormat>(avf->format);
        }

        if (dstAvFmt != AV_PIX_FMT_NONE) {
            auto mv = out.mutableView();
            sws_scale(sws.get(), avf->data, avf->linesize, 0, h, mv.data.data(), mv.stride.data());
            return Status::Ok();
        }

        RawVideoFrame tmpI420 = RawVideoFrame::create(PixelFormat::I420, w, h, avf->pts);
        auto mv = tmpI420.mutableView();
        sws_scale(sws.get(), avf->data, avf->linesize, 0, h, mv.data.data(), mv.stride.data());
        return VideoConverter::convert(tmpI420.view(), out.mutableView());
    }

    Status drainFrames(std::vector<RawVideoFrame>& outFrames) {
        while (true) {
            const int ret = avcodec_receive_frame(ctx.get(), frame.get());
            if (ret == AVERROR(EAGAIN) || ret == AVERROR_EOF) {
                return Status::Ok();
            }
            if (ret < 0) {
                return Status::Error(ret, "avcodec_receive_frame failed: " + ffErrorString(ret));
            }

            RawVideoFrame raw{};
            Status st = convertDecodedFrame(frame.get(), raw);
            av_frame_unref(frame.get());
            if (!st.ok()) {
                return st;
            }
            outFrames.push_back(std::move(raw));
        }
    }
};

VideoDecoder::VideoDecoder() : impl_(std::make_unique<Impl>()) {}
VideoDecoder::~VideoDecoder() = default;
VideoDecoder::VideoDecoder(VideoDecoder&&) noexcept = default;
VideoDecoder& VideoDecoder::operator=(VideoDecoder&&) noexcept = default;

Status VideoDecoder::open(const VideoDecoderConfig& config) {
    close();

    if (config.outputFormat == PixelFormat::Unknown) {
        return Status::Error(-1, "VideoDecoder requires a valid output PixelFormat");
    }
    const AVCodecID codecId = toAvVideoCodecId(config.codec);
    if (codecId == AV_CODEC_ID_NONE) {
        return Status::Error(-1, "Unsupported video codec");
    }

    const AVCodec* codec = config.preferredDecoderName.empty()
                               ? avcodec_find_decoder(codecId)
                               : avcodec_find_decoder_by_name(config.preferredDecoderName.c_str());
    if (codec == nullptr) {
        return Status::Error(-1, "FFmpeg video decoder not found");
    }

    CodecCtxPtr c(avcodec_alloc_context3(codec));
    if (!c) {
        return Status::Error(-1, "Failed to allocate decoder AVCodecContext");
    }
    c->thread_count = config.threadCount > 0 ? config.threadCount : 1;
    c->flags |= AV_CODEC_FLAG_LOW_DELAY;

#if defined(_WIN32)
    AVBufferRef* hwDevRef = nullptr;
    AVPixelFormat chosenHwFmt = AV_PIX_FMT_NONE;
    if (config.preferHardware) {
        bool supportsD3D11 = false;
        for (int i = 0;; ++i) {
            const AVCodecHWConfig* hwCfg = avcodec_get_hw_config(codec, i);
            if (!hwCfg) break;
            if ((hwCfg->methods & AV_CODEC_HW_CONFIG_METHOD_HW_DEVICE_CTX) &&
                hwCfg->device_type == AV_HWDEVICE_TYPE_D3D11VA &&
                hwCfg->pix_fmt == AV_PIX_FMT_D3D11) {
                supportsD3D11 = true;
                break;
            }
        }
        if (supportsD3D11) {
            auto& sharedD3D = detail::SharedD3D11Context::instance();
            if (sharedD3D.ensure().ok() && sharedD3D.device()) {
                hwDevRef = av_hwdevice_ctx_alloc(AV_HWDEVICE_TYPE_D3D11VA);
                if (hwDevRef) {
                    auto* hwDevCtx = reinterpret_cast<AVHWDeviceContext*>(hwDevRef->data);
                    auto* d3d11HwCtx = reinterpret_cast<AVD3D11VADeviceContext*>(hwDevCtx->hwctx);
                    d3d11HwCtx->device = sharedD3D.device();
                    d3d11HwCtx->device->AddRef();
                    if (av_hwdevice_ctx_init(hwDevRef) >= 0) {
                        c->hw_device_ctx = av_buffer_ref(hwDevRef);
                        c->opaque = impl_.get();
                        c->get_format = &Impl::selectHwFormat;
                        chosenHwFmt = AV_PIX_FMT_D3D11;
                    } else {
                        av_buffer_unref(&hwDevRef);
                        hwDevRef = nullptr;
                    }
                }
            }
        }
    }
    impl_->hwPixFmt = chosenHwFmt;
#endif

    const int ret = avcodec_open2(c.get(), codec, nullptr);
    if (ret < 0) {
#if defined(_WIN32)
        if (hwDevRef) {
            av_buffer_unref(&hwDevRef);
        }
        impl_->hwPixFmt = AV_PIX_FMT_NONE;
#endif
        return Status::Error(ret, "avcodec_open2(decoder) failed: " + ffErrorString(ret));
    }

    FramePtr f(av_frame_alloc());
    PacketPtr p(av_packet_alloc());
    if (!f || !p) {
#if defined(_WIN32)
        if (hwDevRef) {
            av_buffer_unref(&hwDevRef);
        }
        impl_->hwPixFmt = AV_PIX_FMT_NONE;
#endif
        return Status::Error(-1, "Failed to allocate decoder AVFrame/AVPacket");
    }

    impl_->ctx = std::move(c);
    impl_->frame = std::move(f);
    impl_->packet = std::move(p);
    impl_->config = config;
#if defined(_WIN32)
    impl_->hwDeviceCtx = hwDevRef;
    impl_->hardwareAccelerated = (chosenHwFmt != AV_PIX_FMT_NONE);
    impl_->activeName = impl_->hardwareAccelerated
                            ? (std::string(codec->name ? codec->name : "") + "_d3d11va")
                            : (codec->name ? std::string(codec->name) : std::string{});
#else
    impl_->hardwareAccelerated = false;
    impl_->activeName = codec->name ? codec->name : "";
#endif
    return Status::Ok();
}

void VideoDecoder::close() noexcept {
    if (impl_) {
        impl_->reset();
    }
}

bool VideoDecoder::isOpen() const noexcept {
    return impl_ && impl_->ctx != nullptr;
}

std::string_view VideoDecoder::activeCodecName() const noexcept {
    return impl_ ? std::string_view(impl_->activeName) : std::string_view{};
}

bool VideoDecoder::isHardwareAccelerated() const noexcept {
    return impl_ && impl_->hardwareAccelerated;
}

const VideoDecoderConfig& VideoDecoder::config() const noexcept {
    static const VideoDecoderConfig kEmpty{};
    return impl_ ? impl_->config : kEmpty;
}

Status VideoDecoder::decode(const VideoFrameView& packet,
                            std::vector<RawVideoFrame>& outFrames) {
    if (!isOpen()) {
        return Status::Error(-1, "VideoDecoder is not open");
    }
    if (packet.data.empty()) {
        return Status::Error(-1, "Empty video packet");
    }

    av_packet_unref(impl_->packet.get());
    const int allocRet = av_new_packet(impl_->packet.get(), static_cast<int>(packet.data.size()));
    if (allocRet < 0) {
        return Status::Error(allocRet, "av_new_packet failed");
    }
    std::memcpy(impl_->packet->data, packet.data.data(), packet.data.size());
    impl_->packet->pts = packet.pts;
    impl_->packet->dts = packet.pts;
    if (packet.isKeyframe) {
        impl_->packet->flags |= AV_PKT_FLAG_KEY;
    }

    const int sendRet = avcodec_send_packet(impl_->ctx.get(), impl_->packet.get());
    av_packet_unref(impl_->packet.get());
    if (sendRet < 0) {
        return Status::Error(sendRet, "avcodec_send_packet failed: " + ffErrorString(sendRet));
    }
    return impl_->drainFrames(outFrames);
}

Status VideoDecoder::flush(std::vector<RawVideoFrame>& outFrames) {
    if (!isOpen()) {
        return Status::Error(-1, "VideoDecoder is not open");
    }
    const int ret = avcodec_send_packet(impl_->ctx.get(), nullptr);
    if (ret < 0 && ret != AVERROR_EOF) {
        return Status::Error(ret, "avcodec_send_packet(flush) failed: " + ffErrorString(ret));
    }
    return impl_->drainFrames(outFrames);
}

} // namespace fluxrtc
