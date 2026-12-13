//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#ifndef FLUXWEBRTC_FLUXRTCPUBLISHSTREAM_H_
#define FLUXWEBRTC_FLUXRTCPUBLISHSTREAM_H_

#include <rtc/FluxRtcStream.h>
#include <rtc/FluxRtcContext.h>

#include <internal/rtc/FluxPacketBatch.h>
#include <rtp/FluxRtcpXr.h>
#include <rtp/FluxRtcpRR.h>
#include <rtp/FluxRtcpNack.h>
#include <rtp/FluxRtpPacket.h>
#include <rtp/FluxRtcpPsfbCommon.h>

#include <internal/util/buffer/FluxBuffer.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>

class FluxRtcPush {
public:
	static constexpr size_t kVideoNackCapacity = 1024;
	static constexpr size_t kAudioNackCapacity = 256;

	FluxRtcPush(uint32_t audioSsrc, uint32_t videoSsrc);
	~FluxRtcPush() = default;

	FluxRtcPush(const FluxRtcPush&) = delete;
	FluxRtcPush& operator=(const FluxRtcPush&) = delete;
	FluxRtcPush(FluxRtcPush&&) = delete;
	FluxRtcPush& operator=(FluxRtcPush&&) = delete;

	int32_t onVideo(FluxRtcContext* context, const std::shared_ptr<const fluxrtc::detail::PacketBatch>& videoBatch);
	int32_t onAudio(FluxRtcContext* context, const std::shared_ptr<const fluxrtc::detail::PacketBatch>& audioBatch);
	int32_t sendRtcpSr(FluxRtcContext* context);
	int32_t onRtcpNack(FluxRtcContext* context, FluxRtcpCommon* rtcp);
	int32_t onRtcpXr(FluxRtcContext* context, FluxRtcpCommon* rtcp);
	int32_t onRtcpRr(FluxRtcContext* context, FluxRtcpCommon* rtcp);
	int32_t onRtcp(FluxRtcContext* context, FluxRtcpCommon* rtcp);
	int32_t onRtcpPsFeedback(FluxRtcContext* context, FluxRtcpCommon* rtcp);
	int32_t checkTwcc(FluxRtcContext* context);
	int32_t checkBandwidth(FluxRtcContext* context);

	FluxPushStream pubStream{};

private:
	struct NackSlot {
		std::shared_ptr<const fluxrtc::detail::PacketBatch> batch;
		uint32_t sliceIndex{0};
		uint16_t sequence{0};
		bool occupied{false};
	};

	int32_t onRecvNack(FluxRtcContext* context, fluxbool isVideo, FluxRtcpNack* nack);

	std::mutex nackMutex_;
	std::array<NackSlot, kVideoNackCapacity> videoNackSlots_{};
	std::array<NackSlot, kAudioNackCapacity> audioNackSlots_{};
};

#endif /* FLUXWEBRTC_FLUXRTCPUBLISHSTREAM_H_ */
