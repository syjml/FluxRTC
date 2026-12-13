//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//

#ifndef SRC_FLUXPUSH_FLUXPUSHDATASESSION_H_
#define SRC_FLUXPUSH_FLUXPUSHDATASESSION_H_

#include <internal/rtc/FluxPushData.h>
#include <internal/util/buffer/FluxPacket.h>
#include <internal/video/FluxNalu.h>
#include <internal/video/FluxMeta.h>
#include <internal/util/fluxrtptype.h>

#include <cstdint>
#include <memory>

struct FluxPushDataSession {
	uint8_t* buffer = nullptr;
	FluxPacketBuffer* pushDataBuffer = nullptr;
};

class FluxVideoPacketizer {
public:
	virtual ~FluxVideoPacketizer() = default;
	virtual void reset() = 0;
	virtual int32_t onVideo(FluxFrame* videoFrame, fluxbool isLast) = 0;
	virtual int32_t onMeta(FluxH2645Conf* conf, uint64_t timestamp) = 0;
};

struct FluxAudioSession;

class FluxAudioPacketizer {
public:
	explicit FluxAudioPacketizer(FluxPushDataSession* pushData);
	~FluxAudioPacketizer();

	FluxAudioPacketizer(const FluxAudioPacketizer&) = delete;
	FluxAudioPacketizer& operator=(const FluxAudioPacketizer&) = delete;
	FluxAudioPacketizer(FluxAudioPacketizer&&) = delete;
	FluxAudioPacketizer& operator=(FluxAudioPacketizer&&) = delete;

	void reset();
	int32_t onAudio(FluxFrame* audioFrame);

private:
	std::unique_ptr<FluxAudioSession> session_;
};

struct FluxPushAudioDataSession {
	FluxPacketBuffer* pushDataBuffer = nullptr;
	FluxPushData audioData{};
	std::unique_ptr<FluxAudioPacketizer> audioPacket;
};

struct FluxPushVideoDataSession {
	FluxVideoCodec codec = Flux_VED_H264;
	FluxH2645Conf conf{};
	FluxPacketBuffer* pushDataBuffer = nullptr;
	FluxPushData videoData{};
	std::unique_ptr<FluxVideoPacketizer> videoPacket;
};

std::unique_ptr<FluxVideoPacketizer> createH264VideoPacketizer(FluxPushDataSession* pushData);
std::unique_ptr<FluxVideoPacketizer> createH265VideoPacketizer(FluxPushDataSession* pushData);

int32_t flux_create_pushData(FluxPushData* pushData, FluxPacketBuffer* pushDataBuffer);
void flux_destroy_pushData(FluxPushData* pushData);

#endif /* SRC_FLUXPUSH_FLUXPUSHDATASESSION_H_ */
