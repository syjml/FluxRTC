//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//

#include <internal/rtc/FluxPeerConnection.h>

#include <internal/util/sys/FluxLog.h>
#include <internal/util/sys/FluxTime.h>
#include <internal/util/sys/FluxEndian.h>
#include <internal/util/sys/FluxTimestamp.h>

#include <push/FluxPushDataSession.h>

struct FluxPaceSession {
	FluxPacketBuffer* videoPushBuffer = nullptr;
	FluxPushData* audioData = nullptr;
	FluxPushData* videoData = nullptr;

	std::unique_ptr<FluxPushAudioData> audioPushData;
	std::unique_ptr<FluxPushVideoData> videoPushData;

	FluxTimestamp ts;
};

FluxPacer::FluxPacer() : session_(std::make_unique<FluxPaceSession>()) {}

FluxPacer::~FluxPacer() = default;

int32_t FluxPacer::resetAudioTime() {
	if (!session_) {
		return 1;
	}
	session_->ts.initAudioTime();
	return Flux_Ok;
}

int32_t FluxPacer::resetVideoTime() {
	if (!session_) {
		return 1;
	}
	session_->ts.initVideoTime();
	return Flux_Ok;
}

FluxPushData* FluxPacer::getAudioData(FluxFrame* frame) {
	if (!session_ || !session_->audioPushData || frame == nullptr) {
		return nullptr;
	}
	session_->ts.setAudioTime();
	frame->pts = session_->ts.audioTimestamp();
	return session_->audioPushData->getData(frame);
}

FluxPushData* FluxPacer::getVideoData(FluxFrame* frame) {
	if (!session_ || !session_->videoPushData || frame == nullptr) {
		return nullptr;
	}
	FluxFrame localFrame = *frame;
	if (session_->videoPushData->hasMediaPayload(&localFrame)) {
		session_->ts.setVideoTime(localFrame.pts);
		localFrame.pts = session_->ts.videoTimestamp();
	}
	return session_->videoPushData->getData(&localFrame);
}

int32_t FluxPacer::initAudio(FluxAudioCodec acodec, int32_t sample, int32_t channel) {
	if (!session_) {
		return 1;
	}
	session_->audioPushData = std::make_unique<FluxPushAudioData>(
	    acodec, static_cast<uint32_t>(sample), static_cast<uint32_t>(channel));
	session_->audioData = session_->audioPushData->data();
	session_->ts.setAudioSample(static_cast<uint32_t>(sample));
	session_->ts.initAudioTime();
	return Flux_Ok;
}

int32_t FluxPacer::initVideo(FluxVideoCodec vcodec, int32_t pktCount) {
	if (!session_) {
		return 1;
	}
	session_->videoPushData = std::make_unique<FluxPushVideoData>(vcodec, static_cast<uint32_t>(pktCount));
	session_->videoData = session_->videoPushData->data();
	session_->videoPushBuffer = session_->videoPushData->packetBuffer();
	session_->ts.initVideoTime();
	return Flux_Ok;
}

int32_t FluxPacer::reset() {
	if (!session_) {
		return 1;
	}
	session_->ts.initVideoTime();
	session_->ts.initAudioTime();

	if (session_->audioPushData) {
		session_->audioPushData->reset();
	}
	if (session_->videoPushData) {
		session_->videoPushData->reset();
	}
	return Flux_Ok;
}
