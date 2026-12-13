//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#include <internal/audio/FluxAudioUtil.h>

#include <cstring>

namespace fluxrtc::audio {

void AudioResampler::updateParameters() {
    inFrames_ = inSampleRate_ * frameDurationMs_ / 1000;
    outFrames_ = outSampleRate_ * frameDurationMs_ / 1000;
    inBytes_ = inFrames_ * inChannels_ * static_cast<int32_t>(sizeof(int16_t));
    outBytes_ = outFrames_ * outChannels_ * static_cast<int32_t>(sizeof(int16_t));
    needsTransform_ = (inSampleRate_ != outSampleRate_) || (inChannels_ != outChannels_);
    initialized_ = false;
}

void AudioResampler::configure(int32_t inSampleRate, int32_t inChannels,
                               int32_t outSampleRate, int32_t outChannels,
                               int32_t frameDurationMs) {
    inSampleRate_ = inSampleRate;
    inChannels_ = inChannels;
    outSampleRate_ = outSampleRate;
    outChannels_ = outChannels;
    frameDurationMs_ = frameDurationMs > 0 ? frameDurationMs : 20;
    updateParameters();
}

void AudioResampler::setInputFormat(int32_t sampleRate, int32_t channels) {
    inSampleRate_ = sampleRate;
    inChannels_ = channels;
    updateParameters();
}

void AudioResampler::setOutputFormat(int32_t sampleRate, int32_t channels) {
    outSampleRate_ = sampleRate;
    outChannels_ = channels;
    updateParameters();
}

void AudioResampler::ensureTransformReady() {
    if (initialized_ || !needsTransform_) {
        return;
    }

    if (inChannels_ != outChannels_) {
        channelBuf_.resize(static_cast<size_t>(inFrames_) * static_cast<size_t>(outChannels_));
    }

    if (inSampleRate_ != outSampleRate_) {
        outBuf_.resize(static_cast<size_t>(outFrames_) * static_cast<size_t>(outChannels_));
        resampler_.init(outChannels_, inSampleRate_, outSampleRate_);
    }

    initialized_ = true;
}

int32_t AudioResampler::resample(FluxFrame& frame) {
    if (frame.payload == nullptr || frame.nb <= 0) {
        return Flux_Ok;
    }
    if (!needsTransform_) {
        return Flux_Ok;
    }

    ensureTransformReady();

    const auto* srcPcm = reinterpret_cast<const int16_t*>(frame.payload);
    const size_t srcSamples = static_cast<size_t>(frame.nb) / sizeof(int16_t);
    std::span<const int16_t> stageSpan(srcPcm, srcSamples);

    // Stage 1: Channel layout conversion (mono <-> stereo)
    if (inChannels_ != outChannels_) {
        if (inChannels_ == 1 && outChannels_ == 2) {
            const size_t frames = monoToStereo(stageSpan, channelBuf_);
            stageSpan = std::span<const int16_t>(channelBuf_.data(), frames * 2);
        } else if (inChannels_ == 2 && outChannels_ == 1) {
            const size_t frames = stereoToMono(stageSpan, channelBuf_);
            stageSpan = std::span<const int16_t>(channelBuf_.data(), frames);
        }

        if (inSampleRate_ == outSampleRate_) {
            frame.payload = reinterpret_cast<uint8_t*>(channelBuf_.data());
            frame.nb = static_cast<int32_t>(stageSpan.size() * sizeof(int16_t));
            return Flux_Ok;
        }
    }

    // Stage 2: Sample rate conversion
    if (inSampleRate_ != outSampleRate_) {
        const size_t outFrames = resampler_.process(stageSpan, outBuf_);
        frame.payload = reinterpret_cast<uint8_t*>(outBuf_.data());
        frame.nb = static_cast<int32_t>(outFrames * static_cast<size_t>(outChannels_) * sizeof(int16_t));
    }

    return Flux_Ok;
}

} // namespace fluxrtc::audio
