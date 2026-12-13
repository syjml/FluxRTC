//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//

#ifndef INCLUDE_FLUXPUSH_FLUXPUSHDATA_H_
#define INCLUDE_FLUXPUSH_FLUXPUSHDATA_H_

#include <internal/util/fluxavinfo.h>
#include <internal/util/buffer/FluxPacket.h>

#include <cstdint>
#include <functional>
#include <memory>

struct FluxPushCallback {
	std::function<int32_t(FluxPushData* audioData)> onAudioData;
	std::function<int32_t(FluxPushData* videoData)> onVideoData;
};

struct FluxPushAudioDataSession;
struct FluxPushVideoDataSession;

class FluxPushAudioData {
public:
	FluxPushAudioData(FluxAudioCodec codec, uint32_t sample, uint32_t channel);
	~FluxPushAudioData();

	FluxPushAudioData(const FluxPushAudioData&) = delete;
	FluxPushAudioData& operator=(const FluxPushAudioData&) = delete;
	FluxPushAudioData(FluxPushAudioData&&) = delete;
	FluxPushAudioData& operator=(FluxPushAudioData&&) = delete;

	void reset();
	FluxPushData* getData(FluxFrame* audioFrame);
	int32_t pushAudioData(FluxFrame* audioFrame, FluxPushCallback* callback);
	[[nodiscard]] FluxPushData* data() noexcept;

private:
	std::unique_ptr<FluxPushAudioDataSession> session_;
};

class FluxPushVideoData {
public:
	FluxPushVideoData(FluxVideoCodec codec, uint32_t pktCount);
	~FluxPushVideoData();

	FluxPushVideoData(const FluxPushVideoData&) = delete;
	FluxPushVideoData& operator=(const FluxPushVideoData&) = delete;
	FluxPushVideoData(FluxPushVideoData&&) = delete;
	FluxPushVideoData& operator=(FluxPushVideoData&&) = delete;

	void reset();
	[[nodiscard]] bool hasMediaPayload(const FluxFrame* videoFrame) const;
	FluxPushData* getData(FluxFrame* videoFrame);
	int32_t pushVideoData(FluxFrame* videoFrame, FluxPushCallback* callback);
	[[nodiscard]] FluxPushData* data() noexcept;
	[[nodiscard]] FluxPacketBuffer* packetBuffer() noexcept;

private:
	std::unique_ptr<FluxPushVideoDataSession> session_;
};

void flux_pushData_reset(FluxPushData* pushData);

#endif /* INCLUDE_FLUXPUSH_FLUXPUSHDATA_H_ */
