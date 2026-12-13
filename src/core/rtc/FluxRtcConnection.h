//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//

#ifndef FLUXWEBRTC_FLUXRTCCONNECTION_H_
#define FLUXWEBRTC_FLUXRTCCONNECTION_H_

#include <internal/rtc/FluxPacketBatch.h>
#include <rtc/FluxRtcSession.h>
#include <ice/FluxRtcStun.h>

#include <cstdint>
#include <memory>

class FluxRtcConnection {
public:
	FluxRtcConnection(FluxPeerInfo* peerInfo, FluxPeerCallback* peerCallback);
	~FluxRtcConnection();

	FluxRtcConnection(const FluxRtcConnection&) = delete;
	FluxRtcConnection& operator=(const FluxRtcConnection&) = delete;
	FluxRtcConnection(FluxRtcConnection&&) = delete;
	FluxRtcConnection& operator=(FluxRtcConnection&&) = delete;

	[[nodiscard]] bool isValid() const noexcept { return session_ != nullptr; }

	int32_t addAudioTrack(FluxAudioCodec codec);
	int32_t addVideoTrack(FluxVideoCodec codec);
	int32_t addTransceiver(FluxMediaTrack media, FluxRtcDirection direction);

	int32_t createOffer(char** psdp);
	int32_t createAnswer(char* answer);

	int32_t createDataChannel();

	int32_t setLocalDescription(char* sdp);
	int32_t setRemoteDescription(char* sdp);

	int32_t addIceCandidate(char* candidateStr);

	void close();

	int32_t onVideo(const std::shared_ptr<const fluxrtc::detail::PacketBatch>& videoBatch);
	int32_t onAudio(const std::shared_ptr<const fluxrtc::detail::PacketBatch>& audioBatch);
	int32_t onMessage(FluxFrame* frame);
	int32_t notify(FluxRtcMessageType mess);
	int32_t sendRequestPli();

	[[nodiscard]] fluxbool isAlive() const;
	[[nodiscard]] fluxbool isConnected() const;
	[[nodiscard]] FluxRtcConnectionState connectionState() const noexcept;
	[[nodiscard]] FluxIceCandidateType iceCandidateType() const noexcept;

	void setConnectionState(FluxRtcConnectionState state) noexcept;
	void onConnectionStateChange(FluxRtcConnectionState state);

	void receive(char* data, int32_t size);
	void updateCandidateAddress(char* ip, int32_t port);

private:
	void initSession();
	void initPlay();
	void startUdp();
	void startStunTimer();
	void startTimers();
	void doTimerTask(int32_t taskId);

	int32_t onRtcp(char* data, int32_t nbData);
	int32_t dispatchRtcp(FluxRtcpCommon* rtcp);
	int32_t onRtcpFeedbackTwcc(FluxRtcpCommon* rtcp);
	int32_t onRtcpFeedbackRemb(FluxRtcpCommon* rtcp);

	void updateAddress(fluxrtc::net::IpAddress* address);
	void handleTurnStart();

	std::unique_ptr<FluxRtcSession> session_;
};

#endif /* FLUXWEBRTC_FLUXRTCCONNECTION_H_ */
