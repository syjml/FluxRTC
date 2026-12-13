//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#include <internal/audio/FluxPreProcess.h>

#include <speex/speex_preprocess.h>

namespace fluxrtc::audio {

struct AudioPreProcessor::Impl {
    SpeexPreprocessState* state{nullptr};
    int32_t frameSize{0};
    int32_t sampleRate{0};
    int32_t channels{0};

    ~Impl() {
        close();
    }

    void close() noexcept {
        if (state != nullptr) {
            speex_preprocess_state_destroy(state);
            state = nullptr;
        }
        frameSize = 0;
        sampleRate = 0;
        channels = 0;
    }
};

AudioPreProcessor::AudioPreProcessor()
    : impl_(std::make_unique<Impl>()) {}

AudioPreProcessor::~AudioPreProcessor() = default;
AudioPreProcessor::AudioPreProcessor(AudioPreProcessor&&) noexcept = default;
AudioPreProcessor& AudioPreProcessor::operator=(AudioPreProcessor&&) noexcept = default;

void AudioPreProcessor::init(int32_t frameSize, int32_t sampleRate, int32_t channels) {
    init(frameSize, sampleRate, channels, PreProcessConfig{});
}

void AudioPreProcessor::init(int32_t frameSize, int32_t sampleRate, int32_t channels,
                             const PreProcessConfig& config) {
    if (!impl_) {
        impl_ = std::make_unique<Impl>();
    }
    impl_->close();
    if (frameSize <= 0 || sampleRate <= 0 || channels <= 0) {
        return;
    }

    impl_->state = speex_preprocess_state_init(frameSize, sampleRate);
    if (impl_->state == nullptr) {
        return;
    }

    impl_->frameSize = frameSize;
    impl_->sampleRate = sampleRate;
    impl_->channels = channels;

    int denoise = config.enableDenoise ? 1 : 0;
    int noiseSuppress = config.noiseSuppressDb;
    speex_preprocess_ctl(impl_->state, SPEEX_PREPROCESS_SET_DENOISE, &denoise);
    speex_preprocess_ctl(impl_->state, SPEEX_PREPROCESS_SET_NOISE_SUPPRESS, &noiseSuppress);

    int agc = config.enableAgc ? 1 : 0;
    float agcLevel = config.agcLevel;
    speex_preprocess_ctl(impl_->state, SPEEX_PREPROCESS_SET_AGC, &agc);
    speex_preprocess_ctl(impl_->state, SPEEX_PREPROCESS_SET_AGC_LEVEL, &agcLevel);

    int dereverb = config.enableDereverb ? 1 : 0;
    float dereverbDecay = config.dereverbDecay;
    float dereverbLevel = config.dereverbLevel;
    speex_preprocess_ctl(impl_->state, SPEEX_PREPROCESS_SET_DEREVERB, &dereverb);
    speex_preprocess_ctl(impl_->state, SPEEX_PREPROCESS_SET_DEREVERB_DECAY, &dereverbDecay);
    speex_preprocess_ctl(impl_->state, SPEEX_PREPROCESS_SET_DEREVERB_LEVEL, &dereverbLevel);

    if (config.enableVad) {
        int vad = 1;
        int vadProbStart = config.vadProbStart;
        int vadProbContinue = config.vadProbContinue;
        speex_preprocess_ctl(impl_->state, SPEEX_PREPROCESS_SET_VAD, &vad);
        speex_preprocess_ctl(impl_->state, SPEEX_PREPROCESS_SET_PROB_START, &vadProbStart);
        speex_preprocess_ctl(impl_->state, SPEEX_PREPROCESS_SET_PROB_CONTINUE, &vadProbContinue);
    }
}

void AudioPreProcessor::process(std::span<int16_t> pcm) {
    if (!impl_ || impl_->state == nullptr || pcm.empty()) {
        return;
    }
    speex_preprocess_run(impl_->state, pcm.data());
}

void AudioPreProcessor::reset() noexcept {
    // SpeexPreprocessState does not expose an explicit reset; callers re-init if needed.
}

void AudioPreProcessor::close() noexcept {
    if (impl_) {
        impl_->close();
    }
}

bool AudioPreProcessor::isInitialized() const noexcept {
    return impl_ && impl_->state != nullptr;
}

} // namespace fluxrtc::audio
