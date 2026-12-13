//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//

#ifndef INCLUDE_FLUXRTC_FLUXPEERCONNECTION_H_
#define INCLUDE_FLUXRTC_FLUXPEERCONNECTION_H_

#include <internal/rtc/FluxPacketBatch.h>
#include <internal/util/fluxavinfo.h>

#include <cstdint>
#include <memory>

class FluxPeerConnection {
public:
	FluxPeerConnection() = default;
	~FluxPeerConnection();

	FluxPeerConnection(const FluxPeerConnection&) = delete;
	FluxPeerConnection& operator=(const FluxPeerConnection&) = delete;
	FluxPeerConnection(FluxPeerConnection&&) = delete;
	FluxPeerConnection& operator=(FluxPeerConnection&&) = delete;

	void init();

	int32_t addAudioTrack(FluxAudioCodec codec);
	int32_t addVideoTrack(FluxVideoCodec codec);
	int32_t addTransceiver(FluxMediaTrack media, FluxRtcDirection direction);

	int32_t createOffer(char** psdp);
	int32_t createAnswer(char* answer);
	int32_t createDataChannel();

	int32_t setLocalDescription(char* sdp);
	int32_t setRemoteDescription(char* sdp);

	int32_t close();

	[[nodiscard]] fluxbool isAlive() const;
	[[nodiscard]] fluxbool isConnected() const;

	int32_t onAudio(const std::shared_ptr<const fluxrtc::detail::PacketBatch>& audioBatch);
	int32_t onVideo(const std::shared_ptr<const fluxrtc::detail::PacketBatch>& videoBatch);
	int32_t onMessage(FluxFrame* msgFrame);

	int32_t addIceCandidate(char* candidateStr);
	int32_t sendRtcMessage(FluxRtcMessageType mess);
	int32_t sendRequestPli();

	[[nodiscard]] FluxIceCandidateType iceCandidateType() const;
	[[nodiscard]] FluxRtcConnectionState connectionState() const;

	// Static peer-level helpers used by WHIP/SRS/ZLM signaling adapters
	static void initPeer(FluxPeer* peer);
	static int32_t createOffer(FluxPeer* peer, char** psdp);
	static int32_t setLocalDescription(FluxPeer* peer, char* sdp);
	static int32_t setRemoteDescription(FluxPeer* peer, char* sdp);
	static fluxbool isConnected(const FluxPeer* peer);

	FluxPeer peer{};
};

struct FluxPaceSession;

class FluxPacer {
public:
	FluxPacer();
	~FluxPacer();

	FluxPacer(const FluxPacer&) = delete;
	FluxPacer& operator=(const FluxPacer&) = delete;
	FluxPacer(FluxPacer&&) = delete;
	FluxPacer& operator=(FluxPacer&&) = delete;

	int32_t reset();
	int32_t initAudio(FluxAudioCodec acodec, int32_t sample, int32_t channel);
	int32_t initVideo(FluxVideoCodec vcodec, int32_t pktCount);
	int32_t resetAudioTime();
	int32_t resetVideoTime();
	FluxPushData* getAudioData(FluxFrame* audioFrame);
	FluxPushData* getVideoData(FluxFrame* videoFrame);

private:
	std::unique_ptr<FluxPaceSession> session_;
};

#endif /* INCLUDE_FLUXRTC_FLUXPEERCONNECTION_H_ */
