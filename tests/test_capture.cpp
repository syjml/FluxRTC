//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
// Unit tests for FluxRTC unified C++20 VideoCapture & AudioCapture:
//   - Device enumeration
//   - Synthetic video capture (I420 / BGRA / 90-deg rotation / restart lifecycle)
//   - FileOrUrl video capture via FFmpeg avformat (decodes sample.h264 -> NV12)
//   - Synthetic audio capture (48kHz stereo S16 & 44.1kHz mono Float32)
//   - Live capture -> encode -> decode full pipeline (Video + Audio concurrently)
//   - Error guards
//
#include <fluxrtc/fluxrtc.hpp>

#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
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

// ---------------------------------------------------------------------------
// 1. Host video/audio device enumeration
// ---------------------------------------------------------------------------
void testDeviceEnumeration() {
    const auto vdevs = VideoCapture::enumerateDevices();
    const auto adevs = AudioCapture::enumerateDevices();
    std::cout << "[info] enumerated video devices=" << vdevs.size()
              << ", audio devices=" << adevs.size() << "\n";
    for (const auto& d : vdevs) {
        FLUX_CHECK(!d.id.empty());
        FLUX_CHECK(!d.name.empty());
    }
    for (const auto& d : adevs) {
        FLUX_CHECK(!d.id.empty());
        FLUX_CHECK(!d.name.empty());
    }
}

// ---------------------------------------------------------------------------
// 2. VideoCapture Synthetic mode: format conversion, 90-deg rotation & restart
// ---------------------------------------------------------------------------
void testVideoCaptureSynthetic() {
    VideoCapture cap;
    VideoCaptureConfig cfg{};
    cfg.sourceType = VideoSourceType::Synthetic;
    cfg.width = 160;
    cfg.height = 120;
    cfg.fps = 60;
    cfg.outputFormat = PixelFormat::BGRA;
    cfg.rotation = Rotation::Rotate90;

    FLUX_CHECK(cap.open(cfg).ok());
    FLUX_CHECK(cap.isOpen());
    FLUX_CHECK(!cap.isRunning());
    FLUX_CHECK(cap.activeBackendName() == "synthetic");

    std::mutex mtx;
    std::condition_variable cv;
    int count = 0;
    int64_t lastPts = -1;

    FLUX_CHECK(cap.start([&](const RawVideoFrameView& frame) {
        FLUX_CHECK(frame.isValid());
        FLUX_CHECK(frame.format == PixelFormat::BGRA);
        // 160x120 rotated 90 deg -> 120x160
        FLUX_CHECK(frame.width == 120 && frame.height == 160);
        FLUX_CHECK(frame.pts > lastPts);
        lastPts = frame.pts;

        std::lock_guard<std::mutex> lock(mtx);
        ++count;
        if (count >= 6) {
            cv.notify_all();
        }
    }).ok());
    FLUX_CHECK(cap.isRunning());

    {
        std::unique_lock<std::mutex> lock(mtx);
        FLUX_CHECK(cv.wait_for(lock, 2s, [&] { return count >= 6; }));
    }

    cap.stop();
    FLUX_CHECK(!cap.isRunning());
    FLUX_CHECK(cap.isOpen());

    // Restart with same open config to confirm clean thread re-creation
    int restartCount = 0;
    FLUX_CHECK(cap.start([&](const RawVideoFrameView& frame) {
        FLUX_CHECK(frame.width == 120 && frame.height == 160);
        std::lock_guard<std::mutex> lock(mtx);
        ++restartCount;
        if (restartCount >= 3) {
            cv.notify_all();
        }
    }).ok());
    {
        std::unique_lock<std::mutex> lock(mtx);
        FLUX_CHECK(cv.wait_for(lock, 2s, [&] { return restartCount >= 3; }));
    }

    cap.close();
    FLUX_CHECK(!cap.isOpen() && !cap.isRunning());
}

// ---------------------------------------------------------------------------
// 3. VideoCapture FileOrUrl mode (real FFmpeg avformat + H.264 decode -> NV12)
// ---------------------------------------------------------------------------
void testVideoCaptureFromMediaFile() {
#ifdef FLUX_SAMPLE_H264_PATH
    VideoCapture cap;
    VideoCaptureConfig cfg{};
    cfg.sourceType = VideoSourceType::FileOrUrl;
    cfg.deviceId = FLUX_SAMPLE_H264_PATH;
    cfg.width = 320;
    cfg.height = 180;
    cfg.fps = 60;
    cfg.outputFormat = PixelFormat::NV12;
    cfg.loopFile = true;

    FLUX_CHECK(cap.open(cfg).ok());
    FLUX_CHECK(cap.isOpen());
    FLUX_CHECK(!cap.activeBackendName().empty());

    std::mutex mtx;
    std::condition_variable cv;
    int count = 0;

    FLUX_CHECK(cap.start([&](const RawVideoFrameView& frame) {
        FLUX_CHECK(frame.isValid());
        FLUX_CHECK(frame.format == PixelFormat::NV12);
        FLUX_CHECK(frame.width == 320 && frame.height == 180);
        std::lock_guard<std::mutex> lock(mtx);
        ++count;
        if (count >= 5) {
            cv.notify_all();
        }
    }).ok());

    {
        std::unique_lock<std::mutex> lock(mtx);
        FLUX_CHECK(cv.wait_for(lock, 3s, [&] { return count >= 5; }));
    }

    cap.close();
#endif
}

// ---------------------------------------------------------------------------
// 3b. Local file capture: Compressed passthrough (no re-encode) & Raw pixel file (YUV / RGBA)
// ---------------------------------------------------------------------------
void testFileCaptureDataTypes() {
#ifdef FLUX_SAMPLE_H264_PATH
    // Part A: Compressed H.264 bitstream -> demux passthrough without decode/re-encode
    {
        VideoCapture cap;
        VideoCaptureConfig cfg{};
        cfg.sourceType = VideoSourceType::FileOrUrl;
        cfg.deviceId = FLUX_SAMPLE_H264_PATH;
        cfg.fps = 60;
        cfg.loopFile = true;
        // dataType defaults to Auto -> automatically resolves to Compressed passthrough

        FLUX_CHECK(cap.open(cfg).ok());
        FLUX_CHECK(cap.resolvedDataType() == CaptureDataType::Compressed);
        FLUX_CHECK(cap.compressedCodec() == VideoCodec::H264);
        FLUX_CHECK(cap.activeBackendName() == "demux_passthrough");

        VideoDecoder dec;
        VideoDecoderConfig decCfg{};
        decCfg.codec = VideoCodec::H264;
        FLUX_CHECK(dec.open(decCfg).ok());

        std::mutex mtx;
        std::condition_variable cv;
        int pktCount = 0;
        int decodedFrames = 0;

        FLUX_CHECK(cap.start([&](const CapturedVideoData& item) {
            FLUX_CHECK(item.isCompressed());
            FLUX_CHECK(!item.packet->data.empty());
            FLUX_CHECK(item.packet->codec == VideoCodec::H264);
            std::vector<RawVideoFrame> out;
            FLUX_CHECK(dec.decode(item.packet->asFrameView(), out).ok());
            std::lock_guard<std::mutex> lock(mtx);
            ++pktCount;
            decodedFrames += static_cast<int>(out.size());
            if (pktCount >= 6 && decodedFrames >= 2) {
                cv.notify_all();
            }
        }).ok());

        {
            std::unique_lock<std::mutex> lock(mtx);
            FLUX_CHECK(cv.wait_for(lock, 4s, [&] { return pktCount >= 6 && decodedFrames >= 2; }));
        }
        cap.close();
        dec.close();
        std::cout << "[info] compressed file passthrough: pkts=" << pktCount
                  << " decoded=" << decodedFrames << "\n";
    }
#endif

    // Part B: Unframed raw pixel files (.yuv I420 and .rgba) -> RawFrame -> encode
    {
        const std::string yuvPath = "flux_test_raw_160x120.yuv";
        const std::string rgbaPath = "flux_test_raw_160x120.rgba";

        {
            RawVideoFrame f = RawVideoFrame::create(PixelFormat::I420, 160, 120);
            std::fill(f.mutableBytes().begin(), f.mutableBytes().end(), uint8_t{128});
            std::ofstream ofs(yuvPath, std::ios::binary);
            FLUX_CHECK(ofs.is_open());
            ofs.write(reinterpret_cast<const char*>(f.bytes().data()),
                      static_cast<std::streamsize>(f.bytes().size()));
            ofs.write(reinterpret_cast<const char*>(f.bytes().data()),
                      static_cast<std::streamsize>(f.bytes().size()));
        }
        {
            RawVideoFrame f = RawVideoFrame::create(PixelFormat::RGBA, 160, 120);
            std::fill(f.mutableBytes().begin(), f.mutableBytes().end(), uint8_t{200});
            std::ofstream ofs(rgbaPath, std::ios::binary);
            FLUX_CHECK(ofs.is_open());
            ofs.write(reinterpret_cast<const char*>(f.bytes().data()),
                      static_cast<std::streamsize>(f.bytes().size()));
        }

        auto verifyRawFile = [](const std::string& path) {
            VideoCapture cap;
            VideoCaptureConfig cfg{};
            cfg.sourceType = VideoSourceType::FileOrUrl;
            cfg.deviceId = path;
            cfg.width = 160;
            cfg.height = 120;
            cfg.fps = 60;
            cfg.outputFormat = PixelFormat::I420;
            cfg.loopFile = true;

            FLUX_CHECK(cap.open(cfg).ok());
            FLUX_CHECK(cap.resolvedDataType() == CaptureDataType::RawFrame);
            FLUX_CHECK(cap.activeBackendName() == "rawfile");

            VideoEncoder enc;
            VideoEncoderConfig encCfg{};
            encCfg.codec = VideoCodec::H264;
            encCfg.width = 160;
            encCfg.height = 120;
            encCfg.fps = 30;
            encCfg.bitrateBps = 400'000;
            FLUX_CHECK(enc.open(encCfg).ok());

            std::mutex mtx;
            std::condition_variable cv;
            int rawCount = 0;
            int encPkts = 0;

            FLUX_CHECK(cap.start([&](const CapturedVideoData& item) {
                FLUX_CHECK(item.isRawFrame());
                FLUX_CHECK(item.rawFrame.isValid());
                FLUX_CHECK(item.rawFrame.width == 160 && item.rawFrame.height == 120);
                std::vector<EncodedVideoPacket> pkts;
                FLUX_CHECK(enc.encode(item.rawFrame, pkts).ok());
                std::lock_guard<std::mutex> lock(mtx);
                ++rawCount;
                encPkts += static_cast<int>(pkts.size());
                if (rawCount >= 4 && encPkts >= 1) {
                    cv.notify_all();
                }
            }).ok());

            {
                std::unique_lock<std::mutex> lock(mtx);
                FLUX_CHECK(cv.wait_for(lock, 3s, [&] { return rawCount >= 4 && encPkts >= 1; }));
            }
            cap.close();
            enc.close();
        };

        verifyRawFile(yuvPath);
        verifyRawFile(rgbaPath);
        std::remove(yuvPath.c_str());
        std::remove(rgbaPath.c_str());
        std::cout << "[info] raw pixel file capture (.yuv & .rgba -> encode) OK\n";
    }
}

// ---------------------------------------------------------------------------
// 4. AudioCapture Synthetic mode: S16 stereo & Float32 mono waveform energy
// ---------------------------------------------------------------------------
void testAudioCaptureSynthetic() {
    // 48 kHz stereo S16, 20 ms frames = 960 samples/channel
    {
        AudioCapture cap;
        AudioCaptureConfig cfg{};
        cfg.sourceType = AudioSourceType::Synthetic;
        cfg.sampleRate = 48000;
        cfg.channels = 2;
        cfg.frameDurationMs = 20;
        cfg.outputFormat = AudioSampleFormat::S16;
        cfg.syntheticFrequencyHz = 440.0;

        FLUX_CHECK(cap.open(cfg).ok());
        FLUX_CHECK(cap.activeBackendName() == "synthetic");

        std::mutex mtx;
        std::condition_variable cv;
        int count = 0;
        double sumSq = 0.0;
        size_t nSamples = 0;

        FLUX_CHECK(cap.start([&](const RawAudioFrameView& pcm) {
            FLUX_CHECK(pcm.isValid());
            FLUX_CHECK(pcm.format == AudioSampleFormat::S16);
            FLUX_CHECK(pcm.sampleRate == 48000 && pcm.channels == 2);
            FLUX_CHECK(pcm.samplesPerChannel == 960);

            const auto* s16 = reinterpret_cast<const int16_t*>(pcm.data[0]);
            const size_t total = static_cast<size_t>(pcm.samplesPerChannel) * pcm.channels;
            std::lock_guard<std::mutex> lock(mtx);
            for (size_t i = 0; i < total; ++i) {
                const double v = static_cast<double>(s16[i]) / 32768.0;
                sumSq += v * v;
            }
            nSamples += total;
            ++count;
            if (count >= 5) {
                cv.notify_all();
            }
        }).ok());

        {
            std::unique_lock<std::mutex> lock(mtx);
            FLUX_CHECK(cv.wait_for(lock, 2s, [&] { return count >= 5; }));
        }
        cap.close();

        const double rms = std::sqrt(sumSq / static_cast<double>(nSamples));
        FLUX_CHECK(rms > 0.2 && rms < 0.5);
    }

    // 44.1 kHz mono Float32, 10 ms frames = 441 samples
    {
        AudioCapture cap;
        AudioCaptureConfig cfg{};
        cfg.sourceType = AudioSourceType::Synthetic;
        cfg.sampleRate = 44100;
        cfg.channels = 1;
        cfg.frameDurationMs = 10;
        cfg.outputFormat = AudioSampleFormat::Float32;
        cfg.syntheticFrequencyHz = 880.0;

        FLUX_CHECK(cap.open(cfg).ok());
        std::mutex mtx;
        std::condition_variable cv;
        int count = 0;

        FLUX_CHECK(cap.start([&](const RawAudioFrameView& pcm) {
            FLUX_CHECK(pcm.isValid());
            FLUX_CHECK(pcm.format == AudioSampleFormat::Float32);
            FLUX_CHECK(pcm.sampleRate == 44100 && pcm.channels == 1);
            FLUX_CHECK(pcm.samplesPerChannel == 441);
            std::lock_guard<std::mutex> lock(mtx);
            ++count;
            if (count >= 4) {
                cv.notify_all();
            }
        }).ok());

        {
            std::unique_lock<std::mutex> lock(mtx);
            FLUX_CHECK(cv.wait_for(lock, 2s, [&] { return count >= 4; }));
        }
        cap.close();
    }
}

// ---------------------------------------------------------------------------
// 5. Concurrent live Capture -> Encode -> Decode pipeline (Video H.264 + Audio Opus)
// ---------------------------------------------------------------------------
void testCaptureToCodecPipeline() {
    VideoEncoder venc;
    VideoEncoderConfig vencCfg{};
    vencCfg.codec = VideoCodec::H264;
    vencCfg.width = 320;
    vencCfg.height = 240;
    vencCfg.fps = 30;
    vencCfg.bitrateBps = 500'000;
    vencCfg.preferHardware = true;
    vencCfg.lowLatency = true;
    FLUX_CHECK(venc.open(vencCfg).ok());

    VideoDecoder vdec;
    VideoDecoderConfig vdecCfg{};
    vdecCfg.codec = VideoCodec::H264;
    vdecCfg.outputFormat = PixelFormat::I420;
    FLUX_CHECK(vdec.open(vdecCfg).ok());

    AudioEncoder aenc;
    AudioEncoderConfig aencCfg{};
    aencCfg.codec = AudioCodec::Opus;
    aencCfg.sampleRate = 48000;
    aencCfg.channels = 2;
    aencCfg.frameDurationMs = 20;
    FLUX_CHECK(aenc.open(aencCfg).ok());

    AudioDecoder adec;
    AudioDecoderConfig adecCfg{};
    adecCfg.codec = AudioCodec::Opus;
    adecCfg.outputSampleRate = 48000;
    adecCfg.outputChannels = 2;
    adecCfg.outputFormat = AudioSampleFormat::S16;
    FLUX_CHECK(adec.open(adecCfg).ok());

    VideoCapture vcap;
    VideoCaptureConfig vcapCfg{};
    vcapCfg.sourceType = VideoSourceType::Synthetic;
    vcapCfg.width = 320;
    vcapCfg.height = 240;
    vcapCfg.fps = 30;
    vcapCfg.outputFormat = PixelFormat::I420;
    FLUX_CHECK(vcap.open(vcapCfg).ok());

    AudioCapture acap;
    AudioCaptureConfig acapCfg{};
    acapCfg.sourceType = AudioSourceType::Synthetic;
    acapCfg.sampleRate = 48000;
    acapCfg.channels = 2;
    acapCfg.frameDurationMs = 20;
    acapCfg.outputFormat = AudioSampleFormat::S16;
    FLUX_CHECK(acap.open(acapCfg).ok());

    std::mutex mtx;
    std::condition_variable cv;
    int decodedVideo = 0;
    int decodedAudio = 0;

    FLUX_CHECK(vcap.start([&](const RawVideoFrameView& raw) {
        std::vector<EncodedVideoPacket> pkts;
        FLUX_CHECK(venc.encode(raw, pkts).ok());
        for (const auto& pkt : pkts) {
            std::vector<RawVideoFrame> frames;
            FLUX_CHECK(vdec.decode(pkt.asFrameView(), frames).ok());
            if (!frames.empty()) {
                std::lock_guard<std::mutex> lock(mtx);
                decodedVideo += static_cast<int>(frames.size());
                cv.notify_all();
            }
        }
    }).ok());

    FLUX_CHECK(acap.start([&](const RawAudioFrameView& pcm) {
        std::vector<EncodedAudioPacket> pkts;
        FLUX_CHECK(aenc.encode(pcm, pkts).ok());
        for (const auto& pkt : pkts) {
            std::vector<RawAudioFrame> frames;
            FLUX_CHECK(adec.decode(pkt.asFrameView(), frames).ok());
            if (!frames.empty()) {
                std::lock_guard<std::mutex> lock(mtx);
                decodedAudio += static_cast<int>(frames.size());
                cv.notify_all();
            }
        }
    }).ok());

    {
        std::unique_lock<std::mutex> lock(mtx);
        FLUX_CHECK(cv.wait_for(lock, 4s, [&] {
            return decodedVideo >= 5 && decodedAudio >= 5;
        }));
    }

    vcap.close();
    acap.close();
}

// ---------------------------------------------------------------------------
// 6. Capture error guards
// ---------------------------------------------------------------------------
void testCaptureErrorGuards() {
    VideoCapture vcap;
    FLUX_CHECK(!vcap.start([](const RawVideoFrameView&) {}).ok());

    VideoCaptureConfig badV{};
    badV.sourceType = VideoSourceType::Synthetic;
    badV.width = 0;
    FLUX_CHECK(!vcap.open(badV).ok());

    badV.width = 320;
    badV.height = 240;
    badV.sourceType = VideoSourceType::FileOrUrl;
    badV.deviceId = "/nonexistent/path/to/video.h264";
    FLUX_CHECK(!vcap.open(badV).ok());

    badV.sourceType = VideoSourceType::Synthetic;
    FLUX_CHECK(vcap.open(badV).ok());
    FLUX_CHECK(!vcap.start(VideoCapture::FrameCallback{}).ok());
    FLUX_CHECK(!vcap.start(VideoCapture::DataCallback{}).ok());
    vcap.close();

    AudioCapture acap;
    FLUX_CHECK(!acap.start([](const RawAudioFrameView&) {}).ok());

    AudioCaptureConfig badA{};
    badA.sourceType = AudioSourceType::Synthetic;
    badA.channels = 0;
    FLUX_CHECK(!acap.open(badA).ok());

    badA.channels = 2;
    badA.outputFormat = AudioSampleFormat::S16Planar; // interleaved required
    FLUX_CHECK(!acap.open(badA).ok());
}

#if defined(_WIN32)
// ---------------------------------------------------------------------------
// 7. Windows native screen capture backends (WGC / DXGI / GDI)
// ---------------------------------------------------------------------------
void testWindowsScreenCaptureBackends() {
    // Verify display monitors are enumerated with zero-based screenIndex
    const auto vdevs = VideoCapture::enumerateDevices();
    bool foundScreen = false;
    for (const auto& d : vdevs) {
        if (d.sourceType == VideoSourceType::Screen) {
            FLUX_CHECK(d.screenIndex >= 0);
            foundScreen = true;
            std::cout << "[info] win screen: index=" << d.screenIndex << " name=" << d.name
                      << (d.isDefault ? " (default)" : "") << "\n";
        }
    }
    FLUX_CHECK(foundScreen);

    // Verify screenIndex validation, default screen 0, and DXGI window guard
    {
        VideoCapture cap;
        VideoCaptureConfig cfg{};
        FLUX_CHECK(cfg.screenIndex == 0);
        FLUX_CHECK(cfg.windowHandle == 0);

        cfg.sourceType = VideoSourceType::Screen;
        cfg.screenBackend = ScreenCaptureBackend::GDI;
        cfg.width = 320;
        cfg.height = 180;
        cfg.fps = 15;

        cfg.screenIndex = -1;
        FLUX_CHECK(!cap.open(cfg).ok());

        cfg.screenIndex = 999;
        FLUX_CHECK(!cap.open(cfg).ok());

        cfg.screenIndex = 0;
        cfg.windowHandle = 1;
        cfg.screenBackend = ScreenCaptureBackend::DXGI;
        FLUX_CHECK(!cap.open(cfg).ok());
    }

    auto runBackendCase = [](ScreenCaptureBackend backend, const char* expectedName, bool required) {
        VideoCapture cap;
        VideoCaptureConfig cfg{};
        cfg.sourceType = VideoSourceType::Screen;
        cfg.screenBackend = backend;
        cfg.width = 320;
        cfg.height = 180;
        cfg.fps = 20;
        cfg.outputFormat = PixelFormat::I420;
        cfg.captureCursor = true;
        cfg.hideCaptureBorder = true;
        // Leaving cfg.screenIndex untouched defaults to screen 0
        FLUX_CHECK(cfg.screenIndex == 0);

        const Status openSt = cap.open(cfg);
        if (!openSt.ok()) {
            std::cout << "[warn] screen backend '" << expectedName << "' open failed: "
                      << openSt.message << "\n";
            if (required) {
                FLUX_CHECK(openSt.ok());
            }
            return;
        }

        FLUX_CHECK(cap.isOpen());
        FLUX_CHECK(cap.config().screenIndex == 0);
        FLUX_CHECK(cap.activeBackendName() == expectedName);

        std::mutex mtx;
        std::condition_variable cv;
        int count = 0;
        int64_t lastPts = -1;

        FLUX_CHECK(cap.start([&](const RawVideoFrameView& frame) {
            FLUX_CHECK(frame.isValid());
            FLUX_CHECK(frame.width == 320 && frame.height == 180);
            if (backend == ScreenCaptureBackend::GDI) {
                FLUX_CHECK(!frame.isGpu());
                FLUX_CHECK(frame.format == PixelFormat::I420);
            } else if (frame.isGpu()) {
                // Hardware GPU: WGC & DXGI deliver zero-copy D3D11 textures;
                // on software-only WARP CI runners without ID3D11VideoProcessor, gracefully falls back to CPU scaling.
                FLUX_CHECK(frame.gpu.type == FrameMemoryType::D3D11Texture);
            } else {
                FLUX_CHECK(frame.format == PixelFormat::I420);
            }
            FLUX_CHECK(frame.pts > lastPts);
            lastPts = frame.pts;

            std::lock_guard<std::mutex> lock(mtx);
            ++count;
            if (count >= 3) {
                cv.notify_all();
            }
        }).ok());

        {
            std::unique_lock<std::mutex> lock(mtx);
            FLUX_CHECK(cv.wait_for(lock, 6s, [&] { return count >= 3; }));
        }

        cap.stop();
        FLUX_CHECK(!cap.isRunning());
        FLUX_CHECK(cap.isOpen());

        // Confirm clean restart after explicit stop
        int restartCount = 0;
        FLUX_CHECK(cap.start([&](const RawVideoFrameView& frame) {
            FLUX_CHECK(frame.isValid());
            std::lock_guard<std::mutex> lock(mtx);
            ++restartCount;
            if (restartCount >= 2) {
                cv.notify_all();
            }
        }).ok());
        {
            std::unique_lock<std::mutex> lock(mtx);
            FLUX_CHECK(cv.wait_for(lock, 4s, [&] { return restartCount >= 2; }));
        }

        cap.close();
        FLUX_CHECK(!cap.isOpen() && !cap.isRunning());
        std::cout << "[info] win screen backend '" << expectedName << "' captured & restarted OK\n";
    };

    // GDI works on all desktop sessions; WGC/DXGI require interactive DWM/GPU session
    runBackendCase(ScreenCaptureBackend::GDI, "gdi", true);
    runBackendCase(ScreenCaptureBackend::WGC, "wgc", false);
    runBackendCase(ScreenCaptureBackend::DXGI, "dxgi", false);
}
#endif

}  // namespace

int main() {
    testDeviceEnumeration();
    testVideoCaptureSynthetic();
    testVideoCaptureFromMediaFile();
    testFileCaptureDataTypes();
    testAudioCaptureSynthetic();
    testCaptureToCodecPipeline();
    testCaptureErrorGuards();
#if defined(_WIN32)
    testWindowsScreenCaptureBackends();
#endif

    std::cout << "[PASS] test_capture (all test suites passed)\n";
    return 0;
}
