//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//

#ifndef SRC_FLUXICE_FLUXICEAGENT_H_
#define SRC_FLUXICE_FLUXICEAGENT_H_

#include <internal/util/fluxtype.h>
#include <internal/util/fluxavinfo.h>
#include <ice/FluxRtcStun.h>
#include <sdp/FluxCandidate.h>

#include <cstdint>
#include <memory>

struct FluxIceAgentSession;

class FluxIceAgent {
public:
	FluxIceAgent();
	~FluxIceAgent();

	FluxIceAgent(const FluxIceAgent&) = delete;
	FluxIceAgent& operator=(const FluxIceAgent&) = delete;
	FluxIceAgent(FluxIceAgent&&) = delete;
	FluxIceAgent& operator=(FluxIceAgent&&) = delete;

	void init(void* iceSession);
	void destroy();

	[[nodiscard]] bool isInitialized() const noexcept { return session_ != nullptr; }

	int32_t addRemoteCandidate(char* candidateStr);
	int32_t addRemoteSdpCandidate(FluxCandidate* candidate);
	int32_t addRemoteCandidate2(fluxrtc::net::IpAddress* ip);
	FluxCandidate* getRemoteCandidateByTurn();
	int32_t startGather();
	void stopGather();
	int32_t startConnectivity();
	void stopConnectivity();
	int32_t onStun(FluxStunPacket* response);
	int32_t onServerStun(FluxStunPacket* request);

private:
	std::unique_ptr<FluxIceAgentSession> session_;
};

#endif /* SRC_FLUXICE_FLUXICEAGENT_H_ */
