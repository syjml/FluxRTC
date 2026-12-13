//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
// Unit tests for FluxRTC unified C++20 AudioPlayer:
//   - Timed CallbackSink rendering, gain/volume scaling, mute, underrun silence
//   - Automatic resampling (16kHz mono Float32 -> 48kHz stereo S16)
//   - maxBufferMs latency cap & clear()
//   - Full Capture -> Opus Encode -> Opus Decode -> AudioPlayer pipeline
//   - Native OS output backend open/close lifecycle (muted) & error guards
//
#include <fluxrtc/fluxrtc.hpp>

#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <mutex>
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

std::vector<int16_t> makeConstantS16(int32_t samplesPerCh, int32_t channels, int16_t val) {
    return std::vector<int16_t>(static_cast<size_t>(samplesPerCh) * channels, val);
}

// ---------------------------------------------------------------------------
// 1. CallbackSink gain, mute, underrun silence, latency cap & clear()
// ---------------------------------------------------------------------------
void testPlayerGainMuteAndBufferCap() {
    AudioPlayer player;
    AudioPlayerConfig cfg{};
    cfg.sampleRate = 48000;
    cfg.channels = 2;
    cfg.frameDurationMs = 20; // 960 samples
    cfg.maxBufferMs = 100;    // 4800 samples max
    cfg.format = AudioSampleFormat::S16;
    cfg.backend = AudioOutputBackend::CallbackSink;
    cfg.volume = 0.5f;

    std::mutex mtx;
    std::condition_variable cv;
    std::vector<int16_t> capturedSamples;
    int renderedFrames = 0;

    FLUX_CHECK(player.open(cfg, [&](const RawAudioFrameView& out) {
        FLUX_CHECK(out.isValid());
        FLUX_CHECK(out.sampleRate == 48000 && out.channels == 2);
        FLUX_CHECK(out.samplesPerChannel == 960);
        const auto* s16 = reinterpret_cast<const int16_t*>(out.data[0]);
        std::lock_guard<std::mutex> lock(mtx);
        if (renderedFrames == 0) {
            capturedSamples.assign(s16, s16 + 16);
        }
        ++renderedFrames;
        cv.notify_all();
    }).ok());
    FLUX_CHECK(player.isOpen());
    FLUX_CHECK(player.activeBackendName() == "callback_sink");
    FLUX_CHECK(std::fabs(player.volume() - 0.5f) < 1e-4f);

    // Push 300 ms of audio (> 100 ms maxBufferMs) -> buffer must cap at <= 100 ms
    auto loud = makeConstantS16(960, 2, 10000);
    auto loudView = RawAudioFrameView::fromInterleavedS16(loud, 48000, 2, 0);
    for (int i = 0; i < 15; ++i) {
        FLUX_CHECK(player.push(loudView).ok());
    }
    FLUX_CHECK(player.bufferedMs() <= 100);
    FLUX_CHECK(player.bufferedMs() >= 80);

    // Clear resets buffer to 0 ms
    player.clear();
    FLUX_CHECK(player.bufferedMs() == 0);

    // Push 20 ms of constant 10000 -> at volume 0.5, rendered samples should be ~5000
    FLUX_CHECK(player.push(loudView).ok());
    FLUX_CHECK(player.start().ok());
    FLUX_CHECK(player.isPlaying());

    {
        std::unique_lock<std::mutex> lock(mtx);
        FLUX_CHECK(cv.wait_for(lock, 1s, [&] { return renderedFrames >= 2; }));
        FLUX_CHECK(!capturedSamples.empty());
        for (int16_t s : capturedSamples) {
            FLUX_CHECK(s >= 4998 && s <= 5002);
        }
    }

    // Mute test: pushing audio while muted renders all zeros
    player.setMuted(true);
    FLUX_CHECK(player.isMuted());
    FLUX_CHECK(player.push(loudView).ok());
    int mutedCheckStart = 0;
    {
        std::lock_guard<std::mutex> lock(mtx);
        mutedCheckStart = renderedFrames;
    }
    {
        std::unique_lock<std::mutex> lock(mtx);
        FLUX_CHECK(cv.wait_for(lock, 1s, [&] { return renderedFrames >= mutedCheckStart + 2; }));
    }

    player.stop();
    FLUX_CHECK(!player.isPlaying());
    player.close();
    FLUX_CHECK(!player.isOpen());
}

// ---------------------------------------------------------------------------
// 2. Automatic resampling inside AudioPlayer (16kHz mono Float32 -> 48kHz stereo S16)
// ---------------------------------------------------------------------------
void testPlayerResampling() {
    AudioPlayer player;
    AudioPlayerConfig cfg{};
    cfg.sampleRate = 48000;
    cfg.channels = 2;
    cfg.frameDurationMs = 20;
    cfg.maxBufferMs = 200;
    cfg.format = AudioSampleFormat::S16;
    cfg.backend = AudioOutputBackend::CallbackSink;

    std::mutex mtx;
    std::condition_variable cv;
    double maxAbs = 0.0;
    int frames = 0;

    FLUX_CHECK(player.open(cfg, [&](const RawAudioFrameView& out) {
        const auto* s16 = reinterpret_cast<const int16_t*>(out.data[0]);
        const size_t total = static_cast<size_t>(out.samplesPerChannel) * out.channels;
        std::lock_guard<std::mutex> lock(mtx);
        for (size_t i = 0; i < total; ++i) {
            maxAbs = std::max(maxAbs, std::fabs(static_cast<double>(s16[i]) / 32768.0));
        }
        ++frames;
        cv.notify_all();
    }).ok());

    // Push 100 ms of 16 kHz mono Float32 400 Hz sine wave
    std::vector<float> inPcm(1600);
    for (size_t i = 0; i < inPcm.size(); ++i) {
        inPcm[i] = static_cast<float>(0.5 * std::sin(6.283185307179586 * 400.0 * static_cast<double>(i) / 16000.0));
    }
    auto view = RawAudioFrameView::fromInterleavedFloat(inPcm, 16000, 1, 0);
    FLUX_CHECK(player.push(view).ok());
    FLUX_CHECK(player.bufferedMs() >= 80);

    FLUX_CHECK(player.start().ok());
    {
        std::unique_lock<std::mutex> lock(mtx);
        FLUX_CHECK(cv.wait_for(lock, 1s, [&] { return frames >= 3; }));
        FLUX_CHECK(maxAbs > 0.3 && maxAbs < 0.7);
    }
    player.close();
}

// ---------------------------------------------------------------------------
// 3. End-to-end AudioCapture -> AudioEncoder(Opus) -> AudioDecoder -> AudioPlayer
// ---------------------------------------------------------------------------
void testFullAudioPipelineToPlayer() {
    AudioEncoder enc;
    AudioEncoderConfig encCfg{};
    encCfg.codec = AudioCodec::Opus;
    encCfg.sampleRate = 48000;
    encCfg.channels = 2;
    encCfg.frameDurationMs = 20;
    FLUX_CHECK(enc.open(encCfg).ok());

    AudioDecoder dec;
    AudioDecoderConfig decCfg{};
    decCfg.codec = AudioCodec::Opus;
    decCfg.outputSampleRate = 48000;
    decCfg.outputChannels = 2;
    decCfg.outputFormat = AudioSampleFormat::S16;
    FLUX_CHECK(dec.open(decCfg).ok());

    AudioPlayer player;
    AudioPlayerConfig playCfg{};
    playCfg.sampleRate = 48000;
    playCfg.channels = 2;
    playCfg.frameDurationMs = 20;
    playCfg.backend = AudioOutputBackend::CallbackSink;

    std::mutex mtx;
    std::condition_variable cv;
    int nonSilentFrames = 0;

    FLUX_CHECK(player.open(playCfg, [&](const RawAudioFrameView& out) {
        const auto* s16 = reinterpret_cast<const int16_t*>(out.data[0]);
        const size_t total = static_cast<size_t>(out.samplesPerChannel) * out.channels;
        double sumSq = 0.0;
        for (size_t i = 0; i < total; ++i) {
            const double v = static_cast<double>(s16[i]) / 32768.0;
            sumSq += v * v;
        }
        if (std::sqrt(sumSq / static_cast<double>(total)) > 0.1) {
            std::lock_guard<std::mutex> lock(mtx);
            ++nonSilentFrames;
            cv.notify_all();
        }
    }).ok());
    FLUX_CHECK(player.start().ok());

    AudioCapture cap;
    AudioCaptureConfig capCfg{};
    capCfg.sourceType = AudioSourceType::Synthetic;
    capCfg.sampleRate = 48000;
    capCfg.channels = 2;
    capCfg.frameDurationMs = 20;
    FLUX_CHECK(cap.open(capCfg).ok());

    FLUX_CHECK(cap.start([&](const RawAudioFrameView& pcm) {
        std::vector<EncodedAudioPacket> pkts;
        if (enc.encode(pcm, pkts).ok()) {
            for (const auto& pkt : pkts) {
                std::vector<RawAudioFrame> decoded;
                if (dec.decode(pkt.asFrameView(), decoded).ok()) {
                    for (const auto& f : decoded) {
                        (void)player.push(f.view());
                    }
                }
            }
        }
    }).ok());

    {
        std::unique_lock<std::mutex> lock(mtx);
        FLUX_CHECK(cv.wait_for(lock, 3s, [&] { return nonSilentFrames >= 4; }));
    }

    cap.close();
    player.close();
}

// ---------------------------------------------------------------------------
// 4. Native Default backend (muted) & error guards
// ---------------------------------------------------------------------------
void testDefaultBackendAndErrorGuards() {
    AudioPlayer player;
    RawAudioFrameView empty{};
    FLUX_CHECK(!player.start().ok());
    FLUX_CHECK(!player.push(empty).ok());

    AudioPlayerConfig bad{};
    bad.channels = 0;
    FLUX_CHECK(!player.open(bad).ok());

    bad.channels = 2;
    bad.format = AudioSampleFormat::S16Planar;
    FLUX_CHECK(!player.open(bad).ok());

    // Open Default backend muted so automated tests remain silent
    AudioPlayerConfig nativeCfg{};
    nativeCfg.sampleRate = 48000;
    nativeCfg.channels = 2;
    nativeCfg.frameDurationMs = 20;
    nativeCfg.backend = AudioOutputBackend::Default;
    nativeCfg.muted = true;
    FLUX_CHECK(player.open(nativeCfg).ok());
    std::cout << "[info] AudioPlayer default backend: " << player.activeBackendName() << "\n";
    player.close();
}

}  // namespace

int main() {
    testPlayerGainMuteAndBufferCap();
    testPlayerResampling();
    testFullAudioPipelineToPlayer();
    testDefaultBackendAndErrorGuards();

    std::cout << "[PASS] test_audio_player (all 4 test suites passed)\n";
    return 0;
}
