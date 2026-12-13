//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#ifndef SRC_FLUXRTC_FLUXRTCSESSION_H_
#define SRC_FLUXRTC_FLUXRTCSESSION_H_

#include <rtc/FluxRtcContext.h>

#include <rtc/FluxPull.h>
#include <rtc/FluxPushH.h>
#include <rtc/FluxBandwidth.h>
#include <rtc/FluxDatachannel.h>

#include <rtc/FluxPushStream.h>

#include <ice/FluxIce.h>
#include <internal/util/sys/FluxTimer.h>
#include <rtp/FluxRtcpCompound.h>

#include <cstdint>
#include <memory>

struct FluxRtcSession {
	FluxRtcSession() = default;
	~FluxRtcSession() = default;

	FluxRtcSession(const FluxRtcSession&) = delete;
	FluxRtcSession& operator=(const FluxRtcSession&) = delete;
	FluxRtcSession(FluxRtcSession&&) = delete;
	FluxRtcSession& operator=(FluxRtcSession&&) = delete;

	fluxbool isSendDtls = fluxfalse;
	fluxbool isControlled = fluxfalse;
	fluxbool iceInited = fluxfalse;

	fluxbool isInited = fluxfalse;
	fluxbool activeState = fluxfalse;
	fluxbool enableDatachannel = fluxfalse;

	int32_t startRecv = 0;

	int64_t lastStunTime = 0;
	int64_t sessionTimeout = 0;

	std::unique_ptr<FluxRtpBuffer> playRtpBuffer;

	std::unique_ptr<fluxrtc::PeriodicTimer> tm_1s;
	std::unique_ptr<fluxrtc::PeriodicTimer> tm_100ms;

	std::unique_ptr<FluxRtcPush> push;
	std::unique_ptr<FluxRtcPull> play;
#if Flux_Enable_Datachannel
	std::unique_ptr<FluxDatachannel> datachannel;
#endif

	FluxRtcContext context;
	FluxRtpPacket pushPacket{};
	FluxRtcpCompound rtcp_compound{};

	FluxIce ice;

	char remote_fingerprint[128]{};
};

#endif /* SRC_FLUXRTC_FLUXRTCSESSION_H_ */
