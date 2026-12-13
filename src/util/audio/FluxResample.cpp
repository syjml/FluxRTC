//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#include <internal/audio/FluxResample.h>

#include <speex/speex_resampler.h>

#include <algorithm>

namespace fluxrtc::audio {

struct SpeexResampler::Impl {
    SpeexResamplerState* state{nullptr};
    int32_t channels{0};
    int32_t inSampleRate{0};
    int32_t outSampleRate{0};

    ~Impl() {
        close();
    }

    void close() noexcept {
        if (state != nullptr) {
            speex_resampler_destroy(state);
            state = nullptr;
        }
        channels = 0;
        inSampleRate = 0;
        outSampleRate = 0;
    }
};

SpeexResampler::SpeexResampler()
    : impl_(std::make_unique<Impl>()) {}

SpeexResampler::~SpeexResampler() = default;
SpeexResampler::SpeexResampler(SpeexResampler&&) noexcept = default;
SpeexResampler& SpeexResampler::operator=(SpeexResampler&&) noexcept = default;

void SpeexResampler::init(int32_t channels, int32_t inSampleRate, int32_t outSampleRate, int32_t quality) {
    if (!impl_) {
        impl_ = std::make_unique<Impl>();
    }
    impl_->close();
    if (channels <= 0 || inSampleRate <= 0 || outSampleRate <= 0) {
        return;
    }

    const int32_t clampedQuality = std::clamp(quality, 0, 10);
    int err = 0;
    impl_->state = speex_resampler_init(
        static_cast<spx_uint32_t>(channels),
        static_cast<spx_uint32_t>(inSampleRate),
        static_cast<spx_uint32_t>(outSampleRate),
        clampedQuality,
        &err);
    if (impl_->state != nullptr) {
        impl_->channels = channels;
        impl_->inSampleRate = inSampleRate;
        impl_->outSampleRate = outSampleRate;
    }
}

size_t SpeexResampler::process(std::span<const int16_t> input, std::span<int16_t> output) {
    if (!impl_ || impl_->state == nullptr || impl_->channels <= 0) {
        return 0;
    }
    if (input.empty() || output.empty()) {
        return 0;
    }

    spx_uint32_t inFrames = static_cast<spx_uint32_t>(input.size() / static_cast<size_t>(impl_->channels));
    spx_uint32_t outFrames = static_cast<spx_uint32_t>(output.size() / static_cast<size_t>(impl_->channels));
    if (inFrames == 0 || outFrames == 0) {
        return 0;
    }

    if (impl_->channels == 1) {
        speex_resampler_process_int(impl_->state, 0, input.data(), &inFrames, output.data(), &outFrames);
    } else {
        speex_resampler_process_interleaved_int(impl_->state, input.data(), &inFrames, output.data(), &outFrames);
    }
    return static_cast<size_t>(outFrames);
}

void SpeexResampler::close() noexcept {
    if (impl_) {
        impl_->close();
    }
}

bool SpeexResampler::isInitialized() const noexcept {
    return impl_ && impl_->state != nullptr;
}

int32_t SpeexResampler::channels() const noexcept {
    return impl_ ? impl_->channels : 0;
}

int32_t SpeexResampler::inputSampleRate() const noexcept {
    return impl_ ? impl_->inSampleRate : 0;
}

int32_t SpeexResampler::outputSampleRate() const noexcept {
    return impl_ ? impl_->outSampleRate : 0;
}

} // namespace fluxrtc::audio
