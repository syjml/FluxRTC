//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//

#include <internal/util/sys/FluxTimestamp.h>

void FluxTimestamp::initVideoTime() noexcept {
	preTimestamp_ = 0;
}

void FluxTimestamp::setVideoTime(uint64_t ts) noexcept {
	if (preTimestamp_ == 0) {
		baseTimestamp_ = ts;
		curVideoTimestamp_ = 0;
	} else {
		if (ts <= preTimestamp_) {
			return;
		}
		curVideoTimestamp_ = ts - baseTimestamp_;
	}
	preTimestamp_ = ts;
}

uint64_t FluxTimestamp::videoTimestamp() const noexcept {
	return curVideoTimestamp_ * 9 / 100;
}

uint64_t FluxTimestamp::audioTimestamp() const noexcept {
	return atime_;
}

void FluxTimestamp::initAudioTime() noexcept {
	atime_ = 0;
}

void FluxTimestamp::setAudioSample(uint32_t sample) noexcept {
	unitAudioTime_ = sample / 50;
}

void FluxTimestamp::setAudioTime() noexcept {
	atime_ += unitAudioTime_;
}
