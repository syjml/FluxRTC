//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
// flux_loopback — end-to-end self test without any media server.
//
// Two PeerConnections run in one process: a SendOnly "publisher" and a RecvOnly "player".
// SDP is exchanged in memory (createOffer / setRemoteDescription / createAnswer), then the
// publisher sends every access unit of an Annex-B file over real ICE + DTLS + SRTP on the
// local network and the player verifies that each received picture is bit-exact.
//
//   flux_loopback --file sample.h264 [--codec h264|h265] [--fps 30] [--frames 300] [--out rx.h264]
//
#include <fluxrtc/fluxrtc.hpp>

#include "common/AccessUnitReader.hpp"
#include "common/ExampleUtils.hpp"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <fstream>
#include <functional>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <vector>

using namespace std::chrono;
namespace ex = fluxrtc::examples;

namespace {

// Fingerprint of a picture = all VCL NAL payloads (slice data) concatenated.
// Parameter sets / SEI / AUD are excluded because the RTP layer legitimately regroups them
// (e.g. cached SPS/PPS are re-sent in front of every IDR).
std::string vclFingerprint(std::span<const uint8_t> annexB, fluxrtc::VideoCodec codec) {
    std::string key;
    for (const auto& nalu : fluxrtc::AnnexBScanner(annexB)) {
        if (nalu.isVcl(codec)) {
            key.append(reinterpret_cast<const char*>(nalu.payload.data()), nalu.payload.size());
            key.push_back('\0');
        }
    }
    return key;
}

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
            return state == fluxrtc::ConnectionState::Connected || state == fluxrtc::ConnectionState::Failed;
        });
        return state == fluxrtc::ConnectionState::Connected;
    }
};

bool check(const fluxrtc::Status& st, const char* what) {
    if (!st) {
        std::fprintf(stderr, "[loopback] %s failed (%d): %s\n", what, st.code, st.message.c_str());
        return false;
    }
    return true;
}

} // namespace

int main(int argc, char** argv) {
    const ex::Args args(argc, argv);
    if (!args.has("file")) {
        std::printf("Usage: flux_loopback --file <annexb.h264|h265> [--codec h264|h265] [--fps 30] [--frames N] [--out rx.bin]\n");
        return 1;
    }

    const std::string file = args.get("file");
    const auto codec = args.has("codec") ? ex::parseVideoCodec(args.get("codec")) : ex::guessCodecFromPath(file);
    const int64_t fps = args.getInt("fps", 30);
    if (!codec || fps <= 0) {
        std::fprintf(stderr, "[loopback] invalid --codec or --fps\n");
        return 1;
    }

    auto reader = ex::AccessUnitReader::open(file, *codec);
    if (!reader || reader->empty()) {
        std::fprintf(stderr, "[loopback] cannot read access units from %s\n", file.c_str());
        return 1;
    }
    const size_t first = reader->nextKeyframe(0).value_or(0);
    const size_t total = std::min<size_t>(reader->size() - first, static_cast<size_t>(args.getInt("frames", 300)));
    std::printf("[loopback] %s: %zu frames, codec %s, sending %zu frames at %lld fps\n",
                file.c_str(), reader->size(), ex::toString(*codec), total, static_cast<long long>(fps));

    // Expected pictures (fingerprint -> remaining count; a stream may repeat identical pictures).
    std::unordered_map<std::string, int> expected;
    for (size_t i = 0; i < total; ++i) {
        ++expected[vclFingerprint(reader->at(first + i).data, *codec)];
    }

    // ---------------------------------------------------------------- Player (receiver)
    std::ofstream out;
    if (args.has("out")) {
        out.open(args.get("out"), std::ios::binary | std::ios::trunc);
    }
    std::mutex rxMutex;
    size_t received = 0;
    size_t matched = 0;
    size_t mismatched = 0;
    size_t receivedKeyframes = 0;

    StateWaiter playerState;
    fluxrtc::PeerConfig playerConfig;
    playerConfig.direction = fluxrtc::Direction::RecvOnly;
    playerConfig.enableAudio = false;
    playerConfig.video.codec = *codec;
    playerConfig.localPort = static_cast<uint16_t>(args.getInt("player-port", 16100));

    fluxrtc::PeerCallbacks playerCallbacks;
    playerCallbacks.onConnectionStateChange = [&](fluxrtc::ConnectionState s) {
        std::printf("[player] %s\n", ex::toString(s));
        playerState.set(s);
    };
    playerCallbacks.onVideo = [&](const fluxrtc::VideoFrameView& frame) {
        std::lock_guard<std::mutex> lock(rxMutex);
        ++received;
        if (frame.isKeyframe) {
            ++receivedKeyframes;
        }
        auto it = expected.find(vclFingerprint(frame.data, *codec));
        if (it != expected.end() && it->second > 0) {
            --it->second;
            ++matched;
        } else {
            ++mismatched;
        }
        if (out) {
            out.write(reinterpret_cast<const char*>(frame.data.data()), static_cast<std::streamsize>(frame.data.size()));
        }
    };

    // ---------------------------------------------------------------- Publisher (sender)
    StateWaiter publisherState;
    fluxrtc::PeerConfig publisherConfig;
    publisherConfig.direction = fluxrtc::Direction::SendOnly;
    publisherConfig.enableAudio = false;
    publisherConfig.video.codec = *codec;
    publisherConfig.video.fps = static_cast<int32_t>(fps);
    publisherConfig.localPort = static_cast<uint16_t>(args.getInt("publisher-port", 16000));

    fluxrtc::PeerCallbacks publisherCallbacks;
    publisherCallbacks.onConnectionStateChange = [&](fluxrtc::ConnectionState s) {
        std::printf("[publisher] %s\n", ex::toString(s));
        publisherState.set(s);
    };

    ex::installSignalHandlers();
    fluxrtc::PeerConnection player(playerConfig, std::move(playerCallbacks));
    fluxrtc::PeerConnection publisher(publisherConfig, std::move(publisherCallbacks));

    // ---------------------------------------------------------------- In-memory signaling
    auto offer = publisher.createOffer();
    if (!check(offer.status, "createOffer") || !check(publisher.setLocalDescription(*offer), "publisher.setLocalDescription") ||
        !check(player.setRemoteDescription(*offer), "player.setRemoteDescription")) {
        return 2;
    }
    auto answer = player.createAnswer();
    if (!check(answer.status, "createAnswer") || !check(player.setLocalDescription(*answer), "player.setLocalDescription") ||
        !check(publisher.setRemoteDescription(*answer), "publisher.setRemoteDescription")) {
        return 2;
    }
    if (args.has("verbose")) {
        std::printf("----- offer -----\n%s\n----- answer -----\n%s\n", offer->c_str(), answer->c_str());
    }

    const auto timeout = milliseconds(args.getInt("timeout", 10000));
    if (!publisherState.waitConnected(timeout) || !playerState.waitConnected(timeout)) {
        std::fprintf(stderr, "[loopback] peers did not connect within %lld ms\n", static_cast<long long>(timeout.count()));
        return 3;
    }

    // ---------------------------------------------------------------- Send
    const auto frameInterval = duration_cast<steady_clock::duration>(duration<double>(1.0 / static_cast<double>(fps)));
    const auto start = steady_clock::now();
    size_t sent = 0;
    for (; sent < total && ex::g_running; ++sent) {
        const ex::AccessUnit unit = reader->at(first + sent);
        publisher.sendVideo(unit.data, static_cast<int64_t>(sent) * 1000000 / fps);
        std::this_thread::sleep_until(start + frameInterval * static_cast<int64_t>(sent + 1));
    }
    std::this_thread::sleep_for(milliseconds(500)); // drain jitter buffer

    publisher.close();
    player.close();

    std::lock_guard<std::mutex> lock(rxMutex);
    const double ratio = sent == 0 ? 0.0 : 100.0 * static_cast<double>(matched) / static_cast<double>(sent);
    std::printf("[loopback] sent=%zu received=%zu (keyframes=%zu) bit-exact=%zu mismatched=%zu  => %.1f%%\n",
                sent, received, receivedKeyframes, matched, mismatched, ratio);

    // UDP on a LAN may drop a packet or two; corruption is never acceptable.
    const bool pass = mismatched == 0 && ratio >= 95.0;
    std::printf("[loopback] %s\n", pass ? "PASS" : "FAIL");
    return pass ? 0 : 5;
}
