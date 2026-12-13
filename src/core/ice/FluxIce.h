//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#ifndef SRC_FLUXICE_FLUXICE_H_
#define SRC_FLUXICE_FLUXICE_H_

#include <ice/FluxRtcSocket.h>
#include <ice/FluxIceDef.h>
#include <ice/FluxRtcStun.h>
#include <ice/FluxIceAgent.h>
#include <ice/FluxTurnConnection.h>

#include <internal/util/fluxavinfo.h>
#include <sdp/FluxCandidate.h>

#include <cstdint>
#include <functional>
#include <memory>

struct FluxStunData {
	char* data = nullptr;
	int32_t nb = 0;
};

using FluxTurnStartCallback = std::function<void()>;

struct FluxIceSession {
	int32_t uid = 0;
	int32_t turnUid = 0;
	int32_t localPort = 0;

	fluxbool sdpWithCandidate = fluxfalse;
	fluxbool isTurnAllocated = fluxfalse;
	fluxbool isTurnReady = fluxfalse;
	fluxbool isPaired = fluxfalse;
	FluxSocketProtocol turnSocketProtocol = Flux_Socket_Protocol_Udp;
	FluxSocketProtocol rtcSocketProtocol = Flux_Socket_Protocol_Udp;
	FluxIceCandidateType candidateType = FluxIceHost;
	FluxIceCandidateState iceState = FluxIceNew;
	FluxIceGatheringState gatherState = FluxIceGatherNew;
	FluxIceMode remoteIceMode = FluxIceModeFull;
	FluxIceCandidateType gatherCandidateType = FluxIceHost;
	std::unique_ptr<FluxTurnConnection> turnconn;
	FluxTurnReceiveCallback receive{};
	FluxTurnStartCallback turnStart{};
	void* rtcSession = nullptr;

	FluxIceAgent agent;
	FluxIceServer server{};
	FluxRtcStun stun{};
	FluxIceCallback callback{};
	FluxStunData stunData{};
	char local_ufrag[16]{};
	char remote_ufrag[32]{};
	char localIcePwd[64]{};
	char remoteIcePwd[64]{};
};

class FluxIce {
public:
	FluxIce() = default;
	~FluxIce();

	FluxIce(const FluxIce&) = delete;
	FluxIce& operator=(const FluxIce&) = delete;
	FluxIce(FluxIce&&) = delete;
	FluxIce& operator=(FluxIce&&) = delete;

	void init(void* rtcSession, FluxPeerInfo* peerInfo, FluxPeerCallback* callback,
	          FluxTurnReceiveCallback receive, FluxTurnStartCallback turnStart);
	void destroy();

	[[nodiscard]] bool isInitialized() const noexcept { return initialized_; }

	[[nodiscard]] fluxbool isStunRtp(const char* data, int32_t len) const;
	int32_t onStunRtp(char* data, int32_t len);
	int32_t sendRequestStun();
	void setRequestStunData(const char* data, int32_t nb);
	int32_t addIceCandidate(char* candidateStr);
	int32_t addSdpCandidate(FluxCandidate* candidate);
	int32_t addIceCandidate2(fluxrtc::net::IpAddress* ip);
	int32_t startIceAgent();
	int32_t requestStunServer();
	void onIceStateChange(FluxIceCandidateState iceState);
	int32_t onStunResponse(char* data, int32_t nb);

	FluxIceSession session{};

private:
	void ensureAgent();
	int32_t stunRequest(FluxIceServer* server);

	bool initialized_ = false;
};

#endif /* SRC_FLUXICE_FLUXICE_H_ */
