//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#include <internal/audio/FluxRtcAec.h>

#include <speex/speex_echo.h>
#include <speex/speex_preprocess.h>

namespace fluxrtc::audio {

struct EchoCanceller::Impl {
    SpeexEchoState* echoState{nullptr};
    SpeexPreprocessState* preprocessState{nullptr};
    int32_t frameSize{0};
    int32_t sampleRate{0};
    int32_t channels{0};

    ~Impl() {
        close();
    }

    void close() noexcept {
        if (echoState != nullptr) {
            speex_echo_state_destroy(echoState);
            echoState = nullptr;
        }
        if (preprocessState != nullptr) {
            speex_preprocess_state_destroy(preprocessState);
            preprocessState = nullptr;
        }
        frameSize = 0;
        sampleRate = 0;
        channels = 0;
    }
};

EchoCanceller::EchoCanceller()
    : impl_(std::make_unique<Impl>()) {}

EchoCanceller::~EchoCanceller() = default;
EchoCanceller::EchoCanceller(EchoCanceller&&) noexcept = default;
EchoCanceller& EchoCanceller::operator=(EchoCanceller&&) noexcept = default;

void EchoCanceller::init(int32_t sampleRate, int32_t channels, int32_t frameSize, int32_t echoPathMs) {
    if (!impl_) {
        impl_ = std::make_unique<Impl>();
    }
    impl_->close();
    if (sampleRate <= 0 || channels <= 0 || frameSize <= 0 || echoPathMs <= 0) {
        return;
    }

    const int32_t filterLength = frameSize * echoPathMs / 20;
    impl_->echoState = speex_echo_state_init_mc(frameSize, filterLength, channels, channels);
    if (impl_->echoState == nullptr) {
        return;
    }

    int sr = sampleRate;
    speex_echo_ctl(impl_->echoState, SPEEX_ECHO_SET_SAMPLING_RATE, &sr);

    impl_->preprocessState = speex_preprocess_state_init(frameSize, sampleRate);
    if (impl_->preprocessState != nullptr) {
        speex_preprocess_ctl(impl_->preprocessState, SPEEX_PREPROCESS_SET_ECHO_STATE, impl_->echoState);

        int denoise = 1;
        int noiseSuppress = -25;
        speex_preprocess_ctl(impl_->preprocessState, SPEEX_PREPROCESS_SET_DENOISE, &denoise);
        speex_preprocess_ctl(impl_->preprocessState, SPEEX_PREPROCESS_SET_NOISE_SUPPRESS, &noiseSuppress);

        int echoSuppress = -40;
        int echoSuppressActive = -15;
        speex_preprocess_ctl(impl_->preprocessState, SPEEX_PREPROCESS_SET_ECHO_SUPPRESS, &echoSuppress);
        speex_preprocess_ctl(impl_->preprocessState, SPEEX_PREPROCESS_SET_ECHO_SUPPRESS_ACTIVE, &echoSuppressActive);
    }

    impl_->frameSize = frameSize;
    impl_->sampleRate = sampleRate;
    impl_->channels = channels;
}

void EchoCanceller::cancelEcho(std::span<const int16_t> micInput,
                               std::span<const int16_t> speakerRef,
                               std::span<int16_t> output) {
    if (!impl_ || impl_->echoState == nullptr) {
        return;
    }
    if (micInput.empty() || speakerRef.empty() || output.empty()) {
        return;
    }
    speex_echo_cancellation(impl_->echoState, micInput.data(), speakerRef.data(), output.data());
}

void EchoCanceller::processCapture(std::span<const int16_t> micInput, std::span<int16_t> output) {
    if (!impl_ || impl_->echoState == nullptr || micInput.empty() || output.empty()) {
        return;
    }
    speex_echo_capture(impl_->echoState, micInput.data(), output.data());
}

void EchoCanceller::processPlayback(std::span<const int16_t> speakerRef) {
    if (!impl_ || impl_->echoState == nullptr || speakerRef.empty()) {
        return;
    }
    speex_echo_playback(impl_->echoState, speakerRef.data());
}

void EchoCanceller::preprocess(std::span<int16_t> pcm) {
    if (!impl_ || impl_->preprocessState == nullptr || pcm.empty()) {
        return;
    }
    speex_preprocess_run(impl_->preprocessState, pcm.data());
}

void EchoCanceller::reset() noexcept {
    if (impl_ && impl_->echoState != nullptr) {
        speex_echo_state_reset(impl_->echoState);
    }
}

void EchoCanceller::close() noexcept {
    if (impl_) {
        impl_->close();
    }
}

bool EchoCanceller::isInitialized() const noexcept {
    return impl_ && impl_->echoState != nullptr;
}

int32_t EchoCanceller::frameSize() const noexcept {
    return impl_ ? impl_->frameSize : 0;
}

} // namespace fluxrtc::audio
