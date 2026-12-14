//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
// flux_capture_push — end-to-end capture -> encode -> WebRTC push (or local loopback decode).
//
// Usage:
//   flux_capture_push --list-devices
//   flux_capture_push [--source synthetic|camera|screen|file] [--device <id|path>]
//                     [--screen <index>] [--screen-backend default|wgc|dxgi|gdi]
//                     [--codec h264|h265] [--width 640] [--height 360] [--fps 30]
//                     [--bitrate 1000000] [--seconds 3] [--url <whip_url>]
//
#include <fluxrtc/fluxrtc.hpp>

#include "common/ExampleUtils.hpp"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

using namespace std::chrono;
namespace ex = fluxrtc::examples;

namespace {

struct StateWaiter {
    std::mutex mutex;
    std::condition_variable cv;
    fluxrtc::ConnectionState state{fluxrtc::ConnectionState::New};

    void set(fluxrtc::ConnectionState s) {
        {
            std::lock_guard<std::mutex> lock(mutex);
            state = s;
        }
        cv.notify_all();
    }

    bool waitConnected(milliseconds timeout) {
        std::unique_lock<std::mutex> lock(mutex);
        cv.wait_for(lock, timeout, [&] {
            return state == fluxrtc::ConnectionState::Connected ||
                   state == fluxrtc::ConnectionState::Failed;
        });
        return state == fluxrtc::ConnectionState::Connected;
    }
};

void printDevices() {
    std::printf("=== Video Devices ===\n");
    const auto vdevs = fluxrtc::VideoCapture::enumerateDevices();
    if (vdevs.empty()) {
        std::printf("  (none detected)\n");
    } else {
        for (const auto& d : vdevs) {
            if (d.sourceType == fluxrtc::VideoSourceType::Screen) {
                std::printf("  [screen] index=%d name=\"%s\"%s\n",
                            d.screenIndex, d.name.c_str(), d.isDefault ? " (default)" : "");
            } else {
                std::printf("  [camera] id=\"%s\" name=\"%s\"%s\n",
                            d.id.c_str(), d.name.c_str(), d.isDefault ? " (default)" : "");
            }
        }
    }

    std::printf("=== Audio Input Devices ===\n");
    const auto adevs = fluxrtc::AudioCapture::enumerateDevices();
    if (adevs.empty()) {
        std::printf("  (none detected)\n");
    } else {
        for (const auto& d : adevs) {
            std::printf("  [mic] id=\"%s\" name=\"%s\"%s\n",
                        d.id.c_str(), d.name.c_str(), d.isDefault ? " (default)" : "");
        }
    }
}

fluxrtc::VideoSourceType parseVideoSource(const std::string& s) {
    if (s == "camera") return fluxrtc::VideoSourceType::Camera;
    if (s == "screen") return fluxrtc::VideoSourceType::Screen;
    if (s == "file") return fluxrtc::VideoSourceType::FileOrUrl;
    return fluxrtc::VideoSourceType::Synthetic;
}

fluxrtc::ScreenCaptureBackend parseScreenBackend(const std::string& s) {
    if (s == "wgc") return fluxrtc::ScreenCaptureBackend::WGC;
    if (s == "dxgi") return fluxrtc::ScreenCaptureBackend::DXGI;
    if (s == "gdi") return fluxrtc::ScreenCaptureBackend::GDI;
    return fluxrtc::ScreenCaptureBackend::Default;
}

} // namespace

int main(int argc, char** argv) {
    const ex::Args args(argc, argv);
    if (args.has("help") || args.has("h")) {
        std::printf(
            "Usage:\n"
            "  flux_capture_push --list-devices\n"
            "  flux_capture_push [--source synthetic|camera|screen|file] [--device <id|path>]\n"
            "                    [--screen <index>] [--screen-backend default|wgc|dxgi|gdi]\n"
            "                    [--codec h264|h265] [--width 640] [--height 360] [--fps 30]\n"
            "                    [--bitrate 1000000] [--seconds 3] [--url <whip_url>]\n");
        return 0;
    }

    if (args.has("list-devices")) {
        printDevices();
        return 0;
    }

    const std::string sourceStr = args.get("source", "synthetic");
    const std::string deviceId = args.get("device", "");
    const int32_t screenIndex = args.getInt("screen", 0);
    const std::string screenBackendStr = args.get("screen-backend", "default");
    const std::string codecStr = args.get("codec", "h264");
    const int32_t width = args.getInt("width", 640);
    const int32_t height = args.getInt("height", 360);
    const int32_t fps = args.getInt("fps", 30);
    const int32_t bitrate = args.getInt("bitrate", 1'000'000);
    const int32_t secondsRun = args.getInt("seconds", 3);
    const std::string whipUrl = args.get("url", "");
    const fluxrtc::VideoCodec vcodec = (codecStr == "h265" || codecStr == "hevc")
                                           ? fluxrtc::VideoCodec::H265
                                           : fluxrtc::VideoCodec::H264;

    // 1. Open video & audio capture sources first so we know if the file is compressed passthrough
    fluxrtc::VideoCapture videoCap;
    fluxrtc::VideoCaptureConfig vcapCfg{};
    vcapCfg.sourceType = parseVideoSource(sourceStr);
    vcapCfg.deviceId = deviceId;
    vcapCfg.screenBackend = parseScreenBackend(screenBackendStr);
    vcapCfg.screenIndex = screenIndex;
    vcapCfg.width = width;
    vcapCfg.height = height;
    vcapCfg.fps = fps;
    vcapCfg.outputFormat = fluxrtc::PixelFormat::NV12;
    if (auto st = videoCap.open(vcapCfg); !st) {
        std::fprintf(stderr, "[capture_push] VideoCapture::open failed: %s\n", st.message.c_str());
        return 1;
    }
    const bool isCompressedPassthrough =
        (videoCap.resolvedDataType() == fluxrtc::CaptureDataType::Compressed);
    const fluxrtc::VideoCodec effectiveVCodec = isCompressedPassthrough ? videoCap.compressedCodec() : vcodec;
    std::printf("[capture_push] VideoCapture: %s (dataType=%s)\n",
                std::string(videoCap.activeBackendName()).c_str(),
                isCompressedPassthrough ? "compressed_passthrough" : "raw_frame");

    // 2. Open video encoder (only needed when capture delivers RawFrame) & audio encoder
    fluxrtc::VideoEncoder videoEnc;
    if (!isCompressedPassthrough) {
        fluxrtc::VideoEncoderConfig vencCfg{};
        vencCfg.codec = effectiveVCodec;
        vencCfg.width = width;
        vencCfg.height = height;
        vencCfg.fps = fps;
        vencCfg.bitrateBps = bitrate;
        vencCfg.gopSize = fps * 2;
        vencCfg.preferHardware = true;
        vencCfg.lowLatency = true;
        if (auto st = videoEnc.open(vencCfg); !st) {
            std::fprintf(stderr, "[capture_push] VideoEncoder::open failed: %s\n", st.message.c_str());
            return 1;
        }
        std::printf("[capture_push] VideoEncoder: %s (%dx%d @ %dfps, %d bps)\n",
                    std::string(videoEnc.activeCodecName()).c_str(), width, height, fps, bitrate);
    } else {
        std::printf("[capture_push] VideoEncoder: bypassed (direct compressed bitstream passthrough)\n");
    }

    fluxrtc::AudioEncoder audioEnc;
    fluxrtc::AudioEncoderConfig aencCfg{};
    aencCfg.codec = fluxrtc::AudioCodec::Opus;
    aencCfg.sampleRate = 48000;
    aencCfg.channels = 2;
    aencCfg.bitrateBps = 64'000;
    aencCfg.frameDurationMs = 20;
    if (auto st = audioEnc.open(aencCfg); !st) {
        std::fprintf(stderr, "[capture_push] AudioEncoder::open failed: %s\n", st.message.c_str());
        return 1;
    }
    std::printf("[capture_push] AudioEncoder: %s (48000Hz 2ch 20ms)\n",
                std::string(audioEnc.activeCodecName()).c_str());

    fluxrtc::AudioCapture audioCap;
    fluxrtc::AudioCaptureConfig acapCfg{};
    acapCfg.sourceType = (vcapCfg.sourceType == fluxrtc::VideoSourceType::Camera)
                             ? fluxrtc::AudioSourceType::Microphone
                             : fluxrtc::AudioSourceType::Synthetic;
    acapCfg.sampleRate = 48000;
    acapCfg.channels = 2;
    acapCfg.frameDurationMs = 20;
    acapCfg.outputFormat = fluxrtc::AudioSampleFormat::S16;
    if (auto st = audioCap.open(acapCfg); !st) {
        // Fallback to synthetic audio if microphone permission is unavailable
        acapCfg.sourceType = fluxrtc::AudioSourceType::Synthetic;
        if (auto st2 = audioCap.open(acapCfg); !st2) {
            std::fprintf(stderr, "[capture_push] AudioCapture::open failed: %s\n", st2.message.c_str());
            return 1;
        }
    }
    std::printf("[capture_push] AudioCapture: %s\n", std::string(audioCap.activeBackendName()).c_str());

    // 3. Configure WebRTC publisher (plus local loopback player + decoders when no --url is given)
    fluxrtc::PeerConfig pubCfg{};
    pubCfg.uid = 1;
    pubCfg.direction = fluxrtc::Direction::SendOnly;
    pubCfg.localPort = 18100;
    pubCfg.enableAudio = true;
    pubCfg.enableVideo = true;
    pubCfg.video.codec = effectiveVCodec;
    pubCfg.video.width = width;
    pubCfg.video.height = height;
    pubCfg.video.fps = fps;
    pubCfg.audio.codec = fluxrtc::AudioCodec::Opus;

    StateWaiter pubWaiter;
    fluxrtc::PeerCallbacks pubCb{};
    pubCb.onConnectionStateChange = [&](fluxrtc::ConnectionState s) { pubWaiter.set(s); };
    pubCb.onKeyframeRequest = [&](uint32_t) {
        if (videoEnc.isOpen()) {
            videoEnc.requestKeyframe();
        }
    };

    fluxrtc::PeerConnection publisher(pubCfg, std::move(pubCb));

    std::unique_ptr<fluxrtc::PeerConnection> player;
    fluxrtc::VideoDecoder videoDec;
    fluxrtc::AudioDecoder audioDec;
    StateWaiter playWaiter;
    std::mutex decVideoMutex;
    std::mutex decAudioMutex;
    std::atomic<int> rxVideoPkts{0};
    std::atomic<int> decodedVideoFrames{0};
    std::atomic<int> rxAudioPkts{0};
    std::atomic<int> decodedAudioFrames{0};

    const bool loopbackMode = whipUrl.empty();
    if (loopbackMode) {
        fluxrtc::VideoDecoderConfig vdecCfg{};
        vdecCfg.codec = effectiveVCodec;
        vdecCfg.outputFormat = fluxrtc::PixelFormat::NV12;
        if (auto st = videoDec.open(vdecCfg); !st) {
            std::fprintf(stderr, "[capture_push] VideoDecoder::open failed: %s\n", st.message.c_str());
            return 1;
        }
        fluxrtc::AudioDecoderConfig adecCfg{};
        adecCfg.codec = fluxrtc::AudioCodec::Opus;
        adecCfg.outputSampleRate = 48000;
        adecCfg.outputChannels = 2;
        adecCfg.outputFormat = fluxrtc::AudioSampleFormat::S16;
        if (auto st = audioDec.open(adecCfg); !st) {
            std::fprintf(stderr, "[capture_push] AudioDecoder::open failed: %s\n", st.message.c_str());
            return 1;
        }

        fluxrtc::PeerConfig playCfg = pubCfg;
        playCfg.uid = 2;
        playCfg.direction = fluxrtc::Direction::RecvOnly;
        playCfg.localPort = 18102;

        fluxrtc::PeerCallbacks playCb{};
        playCb.onConnectionStateChange = [&](fluxrtc::ConnectionState s) { playWaiter.set(s); };
        playCb.onVideo = [&](const fluxrtc::VideoFrameView& fv) {
            rxVideoPkts.fetch_add(1, std::memory_order_relaxed);
            std::lock_guard<std::mutex> lock(decVideoMutex);
            std::vector<fluxrtc::RawVideoFrame> frames;
            if (videoDec.decode(fv, frames).ok()) {
                decodedVideoFrames.fetch_add(static_cast<int>(frames.size()), std::memory_order_relaxed);
            }
        };
        playCb.onAudio = [&](const fluxrtc::AudioFrameView& af) {
            rxAudioPkts.fetch_add(1, std::memory_order_relaxed);
            std::lock_guard<std::mutex> lock(decAudioMutex);
            std::vector<fluxrtc::RawAudioFrame> frames;
            if (audioDec.decode(af, frames).ok()) {
                decodedAudioFrames.fetch_add(static_cast<int>(frames.size()), std::memory_order_relaxed);
            }
        };

        player = std::make_unique<fluxrtc::PeerConnection>(playCfg, std::move(playCb));

        auto offer = publisher.createOffer();
        if (!offer) {
            std::fprintf(stderr, "[capture_push] createOffer failed: %s\n", offer.status.message.c_str());
            return 1;
        }
        if (auto st = publisher.setLocalDescription(*offer); !st) {
            std::fprintf(stderr, "[capture_push] publisher.setLocalDescription failed: %s\n", st.message.c_str());
            return 1;
        }
        if (auto st = player->setRemoteDescription(*offer); !st) {
            std::fprintf(stderr, "[capture_push] player.setRemoteDescription failed: %s\n", st.message.c_str());
            return 1;
        }
        auto answer = player->createAnswer();
        if (!answer) {
            std::fprintf(stderr, "[capture_push] createAnswer failed: %s\n", answer.status.message.c_str());
            return 1;
        }
        if (auto st = player->setLocalDescription(*answer); !st) {
            std::fprintf(stderr, "[capture_push] player.setLocalDescription failed: %s\n", st.message.c_str());
            return 1;
        }
        if (auto st = publisher.setRemoteDescription(*answer); !st) {
            std::fprintf(stderr, "[capture_push] publisher.setRemoteDescription failed: %s\n", st.message.c_str());
            return 1;
        }
        if (!pubWaiter.waitConnected(seconds(10)) || !playWaiter.waitConnected(seconds(10))) {
            std::fprintf(stderr, "[capture_push] local loopback peers did not connect\n");
            return 2;
        }
        std::printf("[capture_push] Local WebRTC loopback connected.\n");
    } else {
        if (auto st = fluxrtc::connectSignaling(publisher, whipUrl); !st) {
            std::fprintf(stderr, "[capture_push] WHIP publish failed: %s\n", st.message.c_str());
            return 2;
        }
        if (!pubWaiter.waitConnected(seconds(10))) {
            std::fprintf(stderr, "[capture_push] publisher did not connect to %s\n", whipUrl.c_str());
            return 2;
        }
        std::printf("[capture_push] Connected to %s.\n", whipUrl.c_str());
    }

    // 4. Start live capture -> encode -> WebRTC send pipelines
    std::atomic<int> txVideoPkts{0};
    std::atomic<int> txAudioPkts{0};
    std::mutex encVideoMutex;
    std::mutex encAudioMutex;

    if (auto st = videoCap.start([&](const fluxrtc::CapturedVideoData& item) {
            if (item.isCompressed()) {
                if (publisher.sendVideo(item.packet->data, item.packet->pts).ok()) {
                    txVideoPkts.fetch_add(1, std::memory_order_relaxed);
                }
                return;
            }
            std::lock_guard<std::mutex> lock(encVideoMutex);
            std::vector<fluxrtc::EncodedVideoPacket> pkts;
            if (videoEnc.encode(item.rawFrame, pkts).ok()) {
                for (const auto& pkt : pkts) {
                    if (publisher.sendVideo(pkt.data, pkt.pts).ok()) {
                        txVideoPkts.fetch_add(1, std::memory_order_relaxed);
                    }
                }
            }
        });
        !st) {
        std::fprintf(stderr, "[capture_push] videoCap.start failed: %s\n", st.message.c_str());
        return 1;
    }

    if (auto st = audioCap.start([&](const fluxrtc::RawAudioFrameView& pcm) {
            std::lock_guard<std::mutex> lock(encAudioMutex);
            std::vector<fluxrtc::EncodedAudioPacket> pkts;
            if (audioEnc.encode(pcm, pkts).ok()) {
                for (const auto& pkt : pkts) {
                    if (publisher.sendAudio(pkt.data, pkt.pts).ok()) {
                        txAudioPkts.fetch_add(1, std::memory_order_relaxed);
                    }
                }
            }
        });
        !st) {
        std::fprintf(stderr, "[capture_push] audioCap.start failed: %s\n", st.message.c_str());
        return 1;
    }

    std::this_thread::sleep_for(seconds(secondsRun));

    videoCap.stop();
    audioCap.stop();
    std::this_thread::sleep_for(milliseconds(150));

    publisher.close();
    if (player) {
        player->close();
    }

    std::printf("[capture_push] txVideo=%d txAudio=%d", txVideoPkts.load(), txAudioPkts.load());
    if (loopbackMode) {
        std::printf(" rxVideo=%d decVideo=%d rxAudio=%d decAudio=%d",
                    rxVideoPkts.load(), decodedVideoFrames.load(),
                    rxAudioPkts.load(), decodedAudioFrames.load());
    }
    std::printf("\n");

    if (loopbackMode) {
        const bool ok = txVideoPkts.load() > 0 && decodedVideoFrames.load() > 0 &&
                        txAudioPkts.load() > 0 && decodedAudioFrames.load() > 0;
        std::printf("[capture_push] %s\n", ok ? "PASS" : "FAIL");
        return ok ? 0 : 1;
    }
    return 0;
}
