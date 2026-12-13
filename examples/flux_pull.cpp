//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
// flux_pull — plays (WHEP) a stream from a WebRTC media server and writes the received
// video as a raw Annex-B elementary stream. Hand the bytes to your own decoder instead of
// a file in a real application; FluxRTC delivers each frame as 4-byte Annex-B with SEI kept.
//
//   flux_pull --url http://127.0.0.1:1985/rtc/v1/whep/?app=live&stream=test \
//             --out received.h264 [--codec h264|h265] [--server whip|srs|zlm] [--duration 10]
//
// Verify the output with: ffprobe received.h264   /   ffplay received.h264
//
#include <fluxrtc/fluxrtc.hpp>

#include "common/ExampleUtils.hpp"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <mutex>
#include <thread>

using namespace std::chrono;
namespace ex = fluxrtc::examples;

namespace {

void printUsage() {
    std::printf(
        "Usage: flux_pull --url <signaling-url> --out <file.h264|h265> [options]\n"
        "  --codec    h264|h265      Expected video codec (default: h264)\n"
        "  --server   whip|srs|zlm   Signaling protocol (default: whip, i.e. WHEP)\n"
        "  --duration <s>            Stop after N seconds (default: run until Ctrl+C)\n"
        "  --port     <n>            Local UDP port (default: 16002)\n");
}

} // namespace

int main(int argc, char** argv) {
    const ex::Args args(argc, argv);
    if (!args.has("url") || !args.has("out")) {
        printUsage();
        return 1;
    }

    const auto codec = ex::parseVideoCodec(args.get("codec", "h264"));
    const auto server = ex::parseServer(args.get("server", "whip"));
    if (!codec || !server) {
        printUsage();
        return 1;
    }

    std::ofstream out(args.get("out"), std::ios::binary | std::ios::trunc);
    if (!out) {
        std::fprintf(stderr, "Cannot open %s for writing\n", args.get("out").c_str());
        return 1;
    }

    fluxrtc::PeerConfig config;
    config.direction = fluxrtc::Direction::RecvOnly;
    config.enableAudio = false;
    config.enableVideo = true;
    config.localPort = static_cast<uint16_t>(args.getInt("port", 16002));
    config.video.codec = *codec;

    std::mutex outMutex;
    std::atomic<uint64_t> frames{0};
    std::atomic<uint64_t> keyframes{0};
    std::atomic<uint64_t> bytes{0};
    std::atomic<bool> gotKeyframe{false};

    fluxrtc::PeerCallbacks callbacks;
    callbacks.onConnectionStateChange = [](fluxrtc::ConnectionState s) {
        std::printf("[pull] connection state: %s\n", ex::toString(s));
        if (s == fluxrtc::ConnectionState::Failed || s == fluxrtc::ConnectionState::Closed) {
            ex::g_running = false;
        }
    };
    callbacks.onVideo = [&](const fluxrtc::VideoFrameView& frame) {
        // Drop leading non-keyframes so the output file starts decodable.
        if (!gotKeyframe && !frame.isKeyframe) {
            return;
        }
        gotKeyframe = true;
        {
            std::lock_guard<std::mutex> lock(outMutex);
            out.write(reinterpret_cast<const char*>(frame.data.data()), static_cast<std::streamsize>(frame.data.size()));
        }
        ++frames;
        bytes += frame.data.size();
        if (frame.isKeyframe) {
            ++keyframes;
        }
    };

    ex::installSignalHandlers();
    fluxrtc::PeerConnection peer(config, std::move(callbacks));

    const std::string url = args.get("url");
    std::printf("[pull] signaling %s ...\n", url.c_str());
    if (auto st = fluxrtc::connectSignaling(peer, url, *server); !st) {
        std::fprintf(stderr, "[pull] signaling failed (%d): %s\n", st.code, st.message.c_str());
        return 2;
    }

    const int64_t durationSec = args.getInt("duration", 0);
    const auto start = steady_clock::now();
    auto lastReport = start;
    uint64_t lastBytes = 0;
    bool askedKeyframe = false;

    while (ex::g_running) {
        std::this_thread::sleep_for(milliseconds(200));
        const auto now = steady_clock::now();

        // Ask the publisher for an IDR if nothing decodable has arrived yet.
        if (!askedKeyframe && !gotKeyframe && peer.isConnected() && now - start > seconds(2)) {
            peer.requestKeyframe();
            askedKeyframe = true;
        }

        if (now - lastReport >= seconds(1)) {
            const uint64_t b = bytes.load();
            std::printf("[pull] frames=%llu  keyframes=%llu  bitrate=%.0f kbps\n",
                        static_cast<unsigned long long>(frames.load()), static_cast<unsigned long long>(keyframes.load()),
                        static_cast<double>(b - lastBytes) * 8.0 / 1000.0 / duration<double>(now - lastReport).count());
            lastBytes = b;
            lastReport = now;
        }
        if (durationSec > 0 && now - start >= seconds(durationSec)) {
            break;
        }
    }

    peer.close();
    {
        std::lock_guard<std::mutex> lock(outMutex);
        out.flush();
    }
    std::printf("[pull] done: %llu frames (%llu keyframes), %llu bytes written to %s\n",
                static_cast<unsigned long long>(frames.load()), static_cast<unsigned long long>(keyframes.load()),
                static_cast<unsigned long long>(bytes.load()), args.get("out").c_str());
    return frames.load() > 0 ? 0 : 4;
}
