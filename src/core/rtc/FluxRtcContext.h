//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#ifndef SRC_FLUXWEBRTC_FLUXRTCCONTEXT_H_
#define SRC_FLUXWEBRTC_FLUXRTCCONTEXT_H_

#include <ice/FluxRtcSocket.h>
#include <rtc/FluxBandwidth.h>

#if Flux_Enable_Dtls
#include <internal/ssl/FluxSsl.h>
#include <ssl/FluxRtcDtls.h>
#include <internal/util/sys/FluxSRtp.h>
#endif

#include <internal/util/sys/FluxVector.h>

#include <internal/util/fluxavinfotype.h>
#include <internal/stream/FluxStreamType.h>

#include <cstdint>

struct FluxRtcTrack {
	uint32_t ssrc = 0;
	uint32_t rtxSsrc = 0;
	uint32_t fecSsrc = 0;
	uint32_t twccId = 0;

	[[nodiscard]] bool hasSsrc(uint32_t targetSsrc) const noexcept {
		return targetSsrc == ssrc || targetSsrc == rtxSsrc || targetSsrc == fecSsrc;
	}
};

class FluxRtcContext {
public:
	FluxRtcContext() = default;
	~FluxRtcContext();

	FluxRtcContext(const FluxRtcContext&) = delete;
	FluxRtcContext& operator=(const FluxRtcContext&) = delete;
	FluxRtcContext(FluxRtcContext&&) = delete;
	FluxRtcContext& operator=(FluxRtcContext&&) = delete;

	void init();
	void destroy();

	[[nodiscard]] bool isInitialized() const noexcept { return initialized_; }
	[[nodiscard]] bool hasTrackSsrc(uint32_t ssrc, bool isAudio) const noexcept;
	[[nodiscard]] FluxRtcTrack* findTrack(uint32_t ssrc) noexcept;

	int32_t twccId = Flux_TWCC_ID;
	uint32_t audioSsrc = 0;
	uint32_t videoSsrc = 0;

	fluxbool enableAudioTrack = fluxfalse;
	fluxbool enableVideoTrack = fluxfalse;
	uint8_t audioPayloadType = FluxOpusPayloadType;
	uint8_t opusPayloadType = FluxOpusPayloadType;
	uint8_t pcmaPayloadType = FluxPcmaPayloadType;
	uint8_t pcmuPayloadType = FluxPcmuPayloadType;

	uint8_t h264PayloadType = FluxH264PayloadType;
	uint8_t h265PayloadType = FluxH265PayloadType;

	FluxRtcDirection audioDirection = FluxInactive;
	FluxRtcDirection videoDirection = FluxInactive;

	FluxAudioCodec audioEncodeCodec = Flux_AED_OPUS;
	FluxVideoCodec videoEncodeCodec = Flux_VED_H264;

	FluxAudioCodec audioDecodeCodec = Flux_AED_OPUS;
	FluxVideoCodec videoDecodeCodec = Flux_VED_H264;

	FluxRtcConnectionState state = Flux_Conn_State_New;

	FluxPeerInfo* peerInfo = nullptr;
	FluxPeerCallback* peerCallback = nullptr;

	FluxRtcSocket* sock = nullptr;

#if Flux_Enable_Dtls
	FluxCertificate* cert = nullptr;
	FluxRtcDtls* dtls = nullptr;
	fluxrtc::SrtpSession* srtp = nullptr;
#endif

	FluxRtcTrack audioTrack{};
	fluxrtc::Vector<FluxRtcTrack> videoTracks;

	FluxBandwidth bandwidth{};
	FluxRtcStats stats{};
#if Flux_Enable_TWCC
	FluxRtcTwcc twcc{};
#endif

private:
	bool initialized_ = false;
};

#endif /* SRC_FLUXWEBRTC_FLUXRTCCONTEXT_H_ */
