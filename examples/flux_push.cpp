//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
// flux_push — publishes a raw H.264/H.265 Annex-B file to a WebRTC media server.
//
// It plays the role of "your encoder": the file is split into access units and each
// one is handed to PeerConnection::sendVideo() at the configured frame rate. FluxRTC
// does no encoding/decoding itself — it only packetizes and transports the bitstream.
//
//   flux_push --url http://127.0.0.1:1985/rtc/v1/whip/?app=live&stream=test \
//             --file sample.h264 [--codec h264|h265] [--fps 30] [--server whip|srs|zlm] [--loop]
//
#include <fluxrtc/fluxrtc.hpp>

#include "common/AccessUnitReader.hpp"
#include "common/ExampleUtils.hpp"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <mutex>
#include <thread>

using namespace std::chrono;
namespace ex = fluxrtc::examples;

namespace {

void printUsage() {
    std::printf(
        "Usage: flux_push --url <signaling-url> --file <annexb.h264|h265> [options]\n"
        "  --codec  h264|h265        Video codec (default: guessed from file extension)\n"
        "  --fps    <n>              Frame rate used for pacing and timestamps (default: 30)\n"
        "  --server whip|srs|zlm     Signaling protocol (default: whip)\n"
        "  --loop                    Restart from the beginning when the file ends\n"
        "  --port   <n>              Local UDP port (default: 16000)\n"
        "  --timeout <ms>            Connection timeout (default: 10000)\n");
}

} // namespace

int main(int argc, char** argv) {
    const ex::Args args(argc, argv);
    if (!args.has("url") || !args.has("file")) {
        printUsage();
        return 1;
    }

    const std::string url = args.get("url");
    const std::string file = args.get("file");
    const auto codec = args.has("codec") ? ex::parseVideoCodec(args.get("codec")) : ex::guessCodecFromPath(file);
    const auto server = ex::parseServer(args.get("server", "whip"));
    const int64_t fps = args.getInt("fps", 30);
    const bool loop = args.has("loop");
    if (!codec || !server || fps <= 0) {
        printUsage();
        return 1;
    }

    auto reader = ex::AccessUnitReader::open(file, *codec);
    if (!reader || reader->empty()) {
        std::fprintf(stderr, "Cannot read access units from %s\n", file.c_str());
        return 1;
    }
    std::printf("Loaded %s: %zu frames (%zu keyframes), codec %s\n",
                file.c_str(), reader->size(), reader->keyframeCount(), ex::toString(*codec));

    // ---------------------------------------------------------------- PeerConnection
    fluxrtc::PeerConfig config;
    config.direction = fluxrtc::Direction::SendOnly;
    config.enableAudio = false;
    config.enableVideo = true;
    config.localPort = static_cast<uint16_t>(args.getInt("port", 16000));
    config.video.codec = *codec;
    config.video.fps = static_cast<int32_t>(fps);

    std::mutex stateMutex;
    std::condition_variable stateCv;
    fluxrtc::ConnectionState state = fluxrtc::ConnectionState::New;
    std::atomic<bool> keyframeRequested{false};

    fluxrtc::PeerCallbacks callbacks;
    callbacks.onConnectionStateChange = [&](fluxrtc::ConnectionState s) {
        std::printf("[push] connection state: %s\n", ex::toString(s));
        {
            std::lock_guard<std::mutex> lock(stateMutex);
            state = s;
        }
        stateCv.notify_all();
    };
    callbacks.onKeyframeRequest = [&](uint32_t ssrc) {
        std::printf("[push] keyframe requested by remote (ssrc=%u)\n", ssrc);
        keyframeRequested = true;
    };

    ex::installSignalHandlers();
    fluxrtc::PeerConnection peer(config, std::move(callbacks));

    std::printf("[push] signaling %s ...\n", url.c_str());
    if (auto st = fluxrtc::connectSignaling(peer, url, *server); !st) {
        std::fprintf(stderr, "[push] signaling failed (%d): %s\n", st.code, st.message.c_str());
        return 2;
    }

    {
        std::unique_lock<std::mutex> lock(stateMutex);
        const auto timeout = milliseconds(args.getInt("timeout", 10000));
        const bool connected = stateCv.wait_for(lock, timeout, [&] {
            return state == fluxrtc::ConnectionState::Connected || state == fluxrtc::ConnectionState::Failed ||
                   !ex::g_running;
        });
        if (!connected || state != fluxrtc::ConnectionState::Connected) {
            std::fprintf(stderr, "[push] not connected (state=%s)\n", ex::toString(state));
            return 3;
        }
    }

    // ---------------------------------------------------------------- Paced send loop
    const auto frameInterval = duration_cast<steady_clock::duration>(duration<double>(1.0 / static_cast<double>(fps)));
    const auto start = steady_clock::now();
    auto lastReport = start;

    size_t index = reader->nextKeyframe(0).value_or(0); // always begin with a decodable picture
    uint64_t sent = 0;
    uint64_t bytes = 0;
    uint64_t bytesSinceReport = 0;

    while (ex::g_running && peer.isConnected()) {
        if (index >= reader->size()) {
            if (!loop) {
                break;
            }
            index = 0;
        }
        if (keyframeRequested.exchange(false)) {
            index = reader->nextKeyframe(index).value_or(index);
        }

        const ex::AccessUnit unit = reader->at(index++);
        const int64_t ptsUs = static_cast<int64_t>(sent) * 1000000 / fps;
        if (auto st = peer.sendVideo(unit.data, ptsUs); !st) {
            std::fprintf(stderr, "[push] sendVideo failed (%d): %s\n", st.code, st.message.c_str());
        }
        ++sent;
        bytes += unit.data.size();
        bytesSinceReport += unit.data.size();

        const auto now = steady_clock::now();
        if (now - lastReport >= seconds(1)) {
            const double secs = duration<double>(now - lastReport).count();
            std::printf("[push] frames=%llu  bitrate=%.0f kbps\n",
                        static_cast<unsigned long long>(sent), static_cast<double>(bytesSinceReport) * 8.0 / 1000.0 / secs);
            bytesSinceReport = 0;
            lastReport = now;
        }

        std::this_thread::sleep_until(start + frameInterval * static_cast<int64_t>(sent));
    }

    std::printf("[push] done: %llu frames, %llu bytes\n",
                static_cast<unsigned long long>(sent), static_cast<unsigned long long>(bytes));
    peer.close();
    return 0;
}
