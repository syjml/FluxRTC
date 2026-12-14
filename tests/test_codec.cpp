//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
// Unit tests for FluxRTC unified C++20 FFmpeg-backed codecs:
//   - VideoEncoder / VideoDecoder (H.264 SW & HW auto-select, H.265, Annex-B,
//     dynamic keyframe/bitrate, auto format conversion & scaling)
//   - AudioEncoder / AudioDecoder (Opus with arbitrary chunk FIFO + resampling,
//     G.711 PCMA/PCMU, S16 & Float32 output)
//
#include <fluxrtc/annexb.hpp>
#include <fluxrtc/audio_codec.hpp>
#include <fluxrtc/audio_frame.hpp>
#include <fluxrtc/video_codec.hpp>
#include <fluxrtc/video_converter.hpp>
#include <fluxrtc/video_frame.hpp>

#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <iostream>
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

// Fill a synthetic moving gradient I420 frame (top-half bright, bottom-half dark).
void fillSyntheticI420(RawVideoFrame& frame, int32_t frameIdx) {
    auto v = frame.mutableView();
    for (int32_t y = 0; y < v.height; ++y) {
        const uint8_t base = (y < v.height / 2) ? 200 : 40;
        for (int32_t x = 0; x < v.width; ++x) {
            v.data[0][y * v.stride[0] + x] =
                static_cast<uint8_t>(base + ((x + frameIdx * 7) % 24));
        }
    }
    const int32_t cw = v.width / 2;
    const int32_t ch = v.height / 2;
    for (int32_t y = 0; y < ch; ++y) {
        for (int32_t x = 0; x < cw; ++x) {
            v.data[1][y * v.stride[1] + x] = static_cast<uint8_t>(100 + (frameIdx % 40));
            v.data[2][y * v.stride[2] + x] = static_cast<uint8_t>(160 - (frameIdx % 40));
        }
    }
}

void verifyAnnexB4Packet(const EncodedVideoPacket& pkt) {
    FLUX_CHECK(pkt.data.size() >= 5);
    FLUX_CHECK(pkt.data[0] == 0x00 && pkt.data[1] == 0x00 &&
               pkt.data[2] == 0x00 && pkt.data[3] == 0x01);
    const auto nalus = AnnexBScanner(pkt.data).collectAll();
    FLUX_CHECK(!nalus.empty());
    for (const auto& n : nalus) {
        FLUX_CHECK(n.startCodeLen == 4);
        FLUX_CHECK(!n.payload.empty());
    }
}

bool containsH264SpsPps(const EncodedVideoPacket& pkt) {
    return extractParameterSets(VideoCodec::H264, pkt.data).ready(VideoCodec::H264);
}

bool containsH265VpsSpsPps(const EncodedVideoPacket& pkt) {
    return extractParameterSets(VideoCodec::H265, pkt.data).ready(VideoCodec::H265);
}

// ---------------------------------------------------------------------------
// 1. H.264 Encoder + Decoder roundtrip, auto-convert/scale,
//    dynamic keyframe request & dynamic bitrate
// ---------------------------------------------------------------------------
void testH264Roundtrip() {
    VideoEncoder enc;
    VideoEncoderConfig encCfg{};
    encCfg.codec = VideoCodec::H264;
    encCfg.width = 320;
    encCfg.height = 240;
    encCfg.fps = 30;
    encCfg.bitrateBps = 600'000;
    encCfg.gopSize = 60;
    encCfg.preferHardware = true;
    encCfg.lowLatency = true;

    Status st = enc.open(encCfg);
    FLUX_CHECK(st.ok());
    FLUX_CHECK(enc.isOpen());
    FLUX_CHECK(!enc.activeCodecName().empty());
    std::cout << "[info] H.264 encoder: " << enc.activeCodecName()
              << " (hw=" << (enc.isHardwareAccelerated() ? "yes" : "no") << ")\n";

    std::vector<EncodedVideoPacket> packets;
    RawVideoFrame i420 = RawVideoFrame::create(PixelFormat::I420, 320, 240);
    RawVideoFrame bgra = RawVideoFrame::create(PixelFormat::BGRA, 320, 240);
    RawVideoFrame largeNv12 = RawVideoFrame::create(PixelFormat::NV12, 640, 480);

    for (int i = 0; i < 15; ++i) {
        if (i == 8) {
            enc.requestKeyframe();
            FLUX_CHECK(enc.setBitrate(900'000).ok());
        }
        fillSyntheticI420(i420, i);
        i420.setPts(static_cast<int64_t>(i) * 3000);

        if (i == 5) {
            // Feed BGRA directly -> encoder auto-converts
            FLUX_CHECK(VideoConverter::convert(i420.view(), bgra.mutableView()).ok());
            bgra.setPts(i420.pts());
            FLUX_CHECK(enc.encode(bgra.view(), packets).ok());
        } else if (i == 10) {
            // Feed 640x480 NV12 -> encoder auto-converts & scales down to 320x240
            FLUX_CHECK(VideoConverter::convertAndScale(i420.view(), largeNv12.mutableView()).ok());
            largeNv12.setPts(i420.pts());
            FLUX_CHECK(enc.encode(largeNv12.view(), packets).ok());
        } else {
            FLUX_CHECK(enc.encode(i420.view(), packets).ok());
        }
    }
    FLUX_CHECK(enc.flush(packets).ok());
    FLUX_CHECK(packets.size() >= 15);

    int keyframeCount = 0;
    for (size_t i = 0; i < packets.size(); ++i) {
        verifyAnnexB4Packet(packets[i]);
        FLUX_CHECK(packets[i].codec == VideoCodec::H264);
        if (packets[i].isKeyframe) {
            ++keyframeCount;
            FLUX_CHECK(containsH264SpsPps(packets[i]));
        }
    }
    // Initial keyframe + forced keyframe at index 8
    FLUX_CHECK(keyframeCount >= 2);
    FLUX_CHECK(packets.front().isKeyframe);

    // Decode all packets with VideoDecoder
    VideoDecoder dec;
    VideoDecoderConfig decCfg{};
    decCfg.codec = VideoCodec::H264;
    decCfg.outputFormat = PixelFormat::I420;
    FLUX_CHECK(dec.open(decCfg).ok());
    FLUX_CHECK(dec.isOpen());

    std::vector<RawVideoFrame> decoded;
    for (const auto& pkt : packets) {
        FLUX_CHECK(dec.decode(pkt.asFrameView(), decoded).ok());
    }
    FLUX_CHECK(dec.flush(decoded).ok());
    FLUX_CHECK(decoded.size() == packets.size());

    // Verify top-half is visibly brighter than bottom-half in decoded output
    // (when hardware D3D11VA zero-copy is active, VideoConverter::convert reads back on demand)
    const auto& sample = decoded.back();
    FLUX_CHECK(sample.width() == 320 && sample.height() == 240);
    RawVideoFrame cpuSample;
    RawVideoFrameView sv = sample.view();
    if (sample.isGpu() || sample.format() != PixelFormat::I420) {
        cpuSample = RawVideoFrame::create(PixelFormat::I420, sample.width(), sample.height(), sample.pts());
        FLUX_CHECK(VideoConverter::convert(sample.view(), cpuSample.mutableView()).ok());
        sv = cpuSample.view();
    }
    const uint8_t topY = sv.data[0][40 * sv.stride[0] + 160];
    const uint8_t botY = sv.data[0][200 * sv.stride[0] + 160];
    FLUX_CHECK(topY > 150 && botY < 100);

    enc.close();
    dec.close();
    FLUX_CHECK(!enc.isOpen() && !dec.isOpen());
}

// ---------------------------------------------------------------------------
// 2. H.264 Hardware-Preferred Auto-Select + RGB24 Decoded Output
// ---------------------------------------------------------------------------
void testH264AutoSelectRoundtrip() {
    VideoEncoder enc;
    VideoEncoderConfig encCfg{};
    encCfg.codec = VideoCodec::H264;
    encCfg.width = 320;
    encCfg.height = 240;
    encCfg.fps = 30;
    encCfg.bitrateBps = 800'000;
    encCfg.gopSize = 30;
    encCfg.preferHardware = true;
    encCfg.lowLatency = true;

    FLUX_CHECK(enc.open(encCfg).ok());
    std::cout << "[info] H.264 auto encoder: " << enc.activeCodecName()
              << " (hw=" << (enc.isHardwareAccelerated() ? "yes" : "no") << ")\n";

    std::vector<EncodedVideoPacket> packets;
    RawVideoFrame i420 = RawVideoFrame::create(PixelFormat::I420, 320, 240);
    for (int i = 0; i < 10; ++i) {
        fillSyntheticI420(i420, i);
        i420.setPts(static_cast<int64_t>(i) * 3000);
        FLUX_CHECK(enc.encode(i420.view(), packets).ok());
    }
    FLUX_CHECK(enc.flush(packets).ok());
    FLUX_CHECK(!packets.empty());
    for (const auto& pkt : packets) {
        verifyAnnexB4Packet(pkt);
    }

    VideoDecoder dec;
    VideoDecoderConfig decCfg{};
    decCfg.codec = VideoCodec::H264;
    decCfg.outputFormat = PixelFormat::RGB24;
    decCfg.preferHardware = false; // Explicitly verify software CPU RGB24 output path
    FLUX_CHECK(dec.open(decCfg).ok());

    std::vector<RawVideoFrame> decoded;
    for (const auto& pkt : packets) {
        FLUX_CHECK(dec.decode(pkt.asFrameView(), decoded).ok());
    }
    FLUX_CHECK(dec.flush(decoded).ok());
    FLUX_CHECK(!decoded.empty());
    FLUX_CHECK(decoded.back().format() == PixelFormat::RGB24);
    FLUX_CHECK(decoded.back().width() == 320 && decoded.back().height() == 240);
}

// ---------------------------------------------------------------------------
// 3. H.265 / HEVC Encode + Decode Roundtrip (VideoToolbox / HW / SW if present)
// ---------------------------------------------------------------------------
void testH265Roundtrip() {
    VideoEncoder enc;
    VideoEncoderConfig encCfg{};
    encCfg.codec = VideoCodec::H265;
    encCfg.width = 320;
    encCfg.height = 240;
    encCfg.fps = 30;
    encCfg.bitrateBps = 800'000;
    encCfg.gopSize = 30;
    encCfg.preferHardware = true;
    encCfg.lowLatency = true;

    Status st = enc.open(encCfg);
    if (!st.ok()) {
        std::cout << "[info] H.265 encoder unavailable on this host (" << st.message << "), skipping H.265 encode\n";
        return;
    }

    std::cout << "[info] H.265 encoder: " << enc.activeCodecName()
              << " (hw=" << (enc.isHardwareAccelerated() ? "yes" : "no") << ")\n";

    std::vector<EncodedVideoPacket> packets;
    RawVideoFrame i420 = RawVideoFrame::create(PixelFormat::I420, 320, 240);
    for (int i = 0; i < 10; ++i) {
        fillSyntheticI420(i420, i);
        i420.setPts(static_cast<int64_t>(i) * 3000);
        FLUX_CHECK(enc.encode(i420.view(), packets).ok());
    }
    FLUX_CHECK(enc.flush(packets).ok());
    FLUX_CHECK(!packets.empty());

    bool sawKeyframe = false;
    for (const auto& pkt : packets) {
        verifyAnnexB4Packet(pkt);
        FLUX_CHECK(pkt.codec == VideoCodec::H265);
        if (pkt.isKeyframe) {
            sawKeyframe = true;
            FLUX_CHECK(containsH265VpsSpsPps(pkt));
        }
    }
    FLUX_CHECK(sawKeyframe);

    VideoDecoder dec;
    VideoDecoderConfig decCfg{};
    decCfg.codec = VideoCodec::H265;
    decCfg.outputFormat = PixelFormat::NV12;
    FLUX_CHECK(dec.open(decCfg).ok());

    std::vector<RawVideoFrame> decoded;
    for (const auto& pkt : packets) {
        FLUX_CHECK(dec.decode(pkt.asFrameView(), decoded).ok());
    }
    FLUX_CHECK(dec.flush(decoded).ok());
    FLUX_CHECK(!decoded.empty());
    FLUX_CHECK(decoded.back().format() == PixelFormat::NV12);
    FLUX_CHECK(decoded.back().width() == 320 && decoded.back().height() == 240);
}

// ---------------------------------------------------------------------------
// 4. Opus Audio Encode + Decode with Resampling (44.1kHz mono Float -> 48kHz stereo Opus)
// ---------------------------------------------------------------------------
void testOpusEncodeDecodeAndResample() {
    AudioEncoder enc;
    AudioEncoderConfig encCfg{};
    encCfg.codec = AudioCodec::Opus;
    encCfg.sampleRate = 48000;
    encCfg.channels = 2;
    encCfg.bitrateBps = 64'000;
    encCfg.frameDurationMs = 20;
    encCfg.enableFec = true;

    FLUX_CHECK(enc.open(encCfg).ok());
    FLUX_CHECK(enc.isOpen());
    FLUX_CHECK(enc.frameSamples() == 960);
    std::cout << "[info] Opus encoder: " << enc.activeCodecName() << "\n";

    // Generate 200 ms of 440 Hz sine wave at 44100 Hz mono Float32, fed in arbitrary 512-sample chunks
    constexpr int32_t kInRate = 44100;
    constexpr int32_t kTotalIn = kInRate / 5; // 200 ms
    std::vector<float> sine(static_cast<size_t>(kTotalIn));
    constexpr double kTwoPi = 6.28318530717958647692;
    for (int32_t i = 0; i < kTotalIn; ++i) {
        sine[static_cast<size_t>(i)] = static_cast<float>(0.5 * std::sin(kTwoPi * 440.0 * i / kInRate));
    }

    std::vector<EncodedAudioPacket> packets;
    for (int32_t offset = 0; offset < kTotalIn; offset += 512) {
        const int32_t chunk = std::min(512, kTotalIn - offset);
        auto view = RawAudioFrameView::fromInterleavedFloat(
            std::span<const float>(sine.data() + offset, static_cast<size_t>(chunk)),
            kInRate, 1, offset);
        FLUX_CHECK(enc.encode(view, packets).ok());
    }
    FLUX_CHECK(enc.flush(packets).ok());
    // 200 ms at 20 ms/frame -> ~10 Opus packets
    FLUX_CHECK(packets.size() >= 9);
    for (const auto& pkt : packets) {
        FLUX_CHECK(pkt.codec == AudioCodec::Opus);
        FLUX_CHECK(!pkt.data.empty());
    }

    // Decode into 48 kHz stereo S16 PCM and verify non-silent waveform energy
    AudioDecoder dec;
    AudioDecoderConfig decCfg{};
    decCfg.codec = AudioCodec::Opus;
    decCfg.outputSampleRate = 48000;
    decCfg.outputChannels = 2;
    decCfg.outputFormat = AudioSampleFormat::S16;
    FLUX_CHECK(dec.open(decCfg).ok());
    FLUX_CHECK(dec.isOpen());

    std::vector<RawAudioFrame> decoded;
    for (const auto& pkt : packets) {
        FLUX_CHECK(dec.decode(pkt.asFrameView(), decoded).ok());
    }
    FLUX_CHECK(dec.flush(decoded).ok());
    FLUX_CHECK(!decoded.empty());

    double sumSq = 0.0;
    size_t sampleCount = 0;
    for (const auto& f : decoded) {
        FLUX_CHECK(f.format() == AudioSampleFormat::S16);
        FLUX_CHECK(f.sampleRate() == 48000 && f.channels() == 2);
        for (int16_t s : f.asS16()) {
            const double norm = static_cast<double>(s) / 32768.0;
            sumSq += norm * norm;
            ++sampleCount;
        }
    }
    FLUX_CHECK(sampleCount >= 48000 / 6);
    const double rms = std::sqrt(sumSq / static_cast<double>(sampleCount));
    FLUX_CHECK(rms > 0.15 && rms < 0.6);
}

// ---------------------------------------------------------------------------
// 5. G.711 PCMA / PCMU roundtrip with Float32 decoder output
// ---------------------------------------------------------------------------
void testG711Roundtrip() {
    for (AudioCodec codec : {AudioCodec::Pcma, AudioCodec::Pcmu}) {
        AudioEncoder enc;
        AudioEncoderConfig encCfg{};
        encCfg.codec = codec;
        encCfg.sampleRate = 8000;
        encCfg.channels = 1;
        encCfg.bitrateBps = 64'000;
        encCfg.frameDurationMs = 20; // 160 samples @ 8 kHz
        FLUX_CHECK(enc.open(encCfg).ok());

        std::vector<int16_t> pcm(320); // 40 ms
        for (size_t i = 0; i < pcm.size(); ++i) {
            pcm[i] = static_cast<int16_t>(12000.0 * std::sin(6.283185307179586 * 500.0 * static_cast<double>(i) / 8000.0));
        }

        std::vector<EncodedAudioPacket> pkts;
        auto view = RawAudioFrameView::fromInterleavedS16(pcm, 8000, 1, 0);
        FLUX_CHECK(enc.encode(view, pkts).ok());
        FLUX_CHECK(enc.flush(pkts).ok());
        FLUX_CHECK(pkts.size() >= 2);

        AudioDecoder dec;
        AudioDecoderConfig decCfg{};
        decCfg.codec = codec;
        decCfg.outputSampleRate = 8000;
        decCfg.outputChannels = 1;
        decCfg.outputFormat = AudioSampleFormat::Float32;
        FLUX_CHECK(dec.open(decCfg).ok());

        std::vector<RawAudioFrame> frames;
        for (const auto& p : pkts) {
            FLUX_CHECK(dec.decode(p.asFrameView(), frames).ok());
        }
        FLUX_CHECK(dec.flush(frames).ok());
        FLUX_CHECK(!frames.empty());
        FLUX_CHECK(frames.front().format() == AudioSampleFormat::Float32);
        FLUX_CHECK(!frames.front().asFloat().empty());
    }
}

// ---------------------------------------------------------------------------
// 6. Error guards on unopened / invalid codec configurations
// ---------------------------------------------------------------------------
void testCodecErrorGuards() {
    VideoEncoder venc;
    std::vector<EncodedVideoPacket> vpkts;
    RawVideoFrame dummy = RawVideoFrame::create(PixelFormat::I420, 64, 64);
    FLUX_CHECK(!venc.encode(dummy.view(), vpkts).ok());
    FLUX_CHECK(!venc.flush(vpkts).ok());
    FLUX_CHECK(!venc.setBitrate(500'000).ok());

    VideoEncoderConfig badV{};
    badV.width = 127; // odd width rejected
    badV.height = 128;
    FLUX_CHECK(!venc.open(badV).ok());

    badV.width = 320;
    badV.height = 240;
    badV.preferredEncoderName = "nonexistent_encoder_xyz";
    FLUX_CHECK(!venc.open(badV).ok());

    VideoDecoder vdec;
    std::vector<RawVideoFrame> vframes;
    VideoFrameView emptyV{};
    FLUX_CHECK(!vdec.decode(emptyV, vframes).ok());
    FLUX_CHECK(!vdec.flush(vframes).ok());

    AudioEncoder aenc;
    std::vector<EncodedAudioPacket> apkts;
    RawAudioFrameView emptyA{};
    FLUX_CHECK(!aenc.encode(emptyA, apkts).ok());
    FLUX_CHECK(!aenc.flush(apkts).ok());

    AudioDecoder adec;
    std::vector<RawAudioFrame> aframes;
    AudioFrameView emptyAPkt{};
    FLUX_CHECK(!adec.decode(emptyAPkt, aframes).ok());
    FLUX_CHECK(!adec.flush(aframes).ok());
}

}  // namespace

int main() {
    testH264Roundtrip();
    testH264AutoSelectRoundtrip();
    testH265Roundtrip();
    testOpusEncodeDecodeAndResample();
    testG711Roundtrip();
    testCodecErrorGuards();

    std::cout << "[PASS] test_codec (all 6 test suites passed)\n";
    return 0;
}
