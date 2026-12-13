//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#pragma once

#include <fluxrtc/export.hpp>
#include <fluxrtc/types.hpp>
#include <fluxrtc/video_frame.hpp>

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace fluxrtc {

// ---------------------------------------------------------------------------
// Video Encoder / Decoder Configuration & Encoded Packet
// ---------------------------------------------------------------------------
struct VideoEncoderConfig {
    VideoCodec codec{VideoCodec::H264};
    int32_t width{1280};
    int32_t height{720};
    int32_t fps{30};
    int32_t bitrateBps{1'500'000};
    int32_t gopSize{60};
    bool preferHardware{true};
    bool lowLatency{true};
    /// Optional explicit FFmpeg encoder name (e.g. "h264_videotoolbox", "hevc_videotoolbox",
    /// "libopenh264", "libx264"). Leave empty for automatic platform selection + fallback.
    std::string preferredEncoderName{};
};

struct EncodedVideoPacket {
    /// Standard Annex-B bitstream (00 00 00 01 start codes). Keyframes include parameter sets.
    std::vector<uint8_t> data{};
    int64_t pts{0};
    int64_t dts{0};
    bool isKeyframe{false};
    VideoCodec codec{VideoCodec::H264};

    [[nodiscard]] VideoFrameView asFrameView(int32_t uid = 0) const noexcept {
        return VideoFrameView{
            .data = data,
            .pts = pts,
            .isKeyframe = isKeyframe,
            .codec = codec,
            .uid = uid,
        };
    }
};

struct VideoDecoderConfig {
    VideoCodec codec{VideoCodec::H264};
    PixelFormat outputFormat{PixelFormat::I420};
    int32_t threadCount{1};
    /// Optional explicit FFmpeg decoder name. Leave empty for default decoder.
    std::string preferredDecoderName{};
};

// ---------------------------------------------------------------------------
// Modern C++20 FFmpeg-Backed Video Encoder (H.264 / H.265 -> Annex-B)
// ---------------------------------------------------------------------------
class FLUX_API VideoEncoder {
public:
    VideoEncoder();
    ~VideoEncoder();

    VideoEncoder(const VideoEncoder&) = delete;
    VideoEncoder& operator=(const VideoEncoder&) = delete;
    VideoEncoder(VideoEncoder&&) noexcept;
    VideoEncoder& operator=(VideoEncoder&&) noexcept;

    [[nodiscard]] Status open(const VideoEncoderConfig& config);
    void close() noexcept;

    [[nodiscard]] bool isOpen() const noexcept;
    [[nodiscard]] std::string_view activeCodecName() const noexcept;
    [[nodiscard]] bool isHardwareAccelerated() const noexcept;
    [[nodiscard]] const VideoEncoderConfig& config() const noexcept;

    /// Schedules the next encoded frame to be an IDR keyframe (maps directly to PLI/FIR).
    void requestKeyframe() noexcept;

    /// Dynamically adjusts target bitrate in bits per second.
    [[nodiscard]] Status setBitrate(int32_t bitrateBps);

    /// Encodes a raw video frame (any supported PixelFormat & resolution; auto-converted/scaled)
    /// and appends any produced Annex-B packets to `outPackets`.
    [[nodiscard]] Status encode(const RawVideoFrameView& frame,
                                std::vector<EncodedVideoPacket>& outPackets);

    /// Flushes delayed frames from the encoder pipeline.
    [[nodiscard]] Status flush(std::vector<EncodedVideoPacket>& outPackets);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// ---------------------------------------------------------------------------
// Modern C++20 FFmpeg-Backed Video Decoder (Annex-B H.264 / H.265 -> RawVideoFrame)
// ---------------------------------------------------------------------------
class FLUX_API VideoDecoder {
public:
    VideoDecoder();
    ~VideoDecoder();

    VideoDecoder(const VideoDecoder&) = delete;
    VideoDecoder& operator=(const VideoDecoder&) = delete;
    VideoDecoder(VideoDecoder&&) noexcept;
    VideoDecoder& operator=(VideoDecoder&&) noexcept;

    [[nodiscard]] Status open(const VideoDecoderConfig& config);
    void close() noexcept;

    [[nodiscard]] bool isOpen() const noexcept;
    [[nodiscard]] std::string_view activeCodecName() const noexcept;
    [[nodiscard]] const VideoDecoderConfig& config() const noexcept;

    /// Decodes an Annex-B encoded video frame (compatible with PeerCallbacks::onVideo)
    /// and appends any decoded raw frames to `outFrames`.
    [[nodiscard]] Status decode(const VideoFrameView& packet,
                                std::vector<RawVideoFrame>& outFrames);

    /// Flushes buffered frames from the decoder.
    [[nodiscard]] Status flush(std::vector<RawVideoFrame>& outFrames);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace fluxrtc
