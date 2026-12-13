//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#ifndef SRC_FLUXICE_FLUXTURNCONNECTION_H_
#define SRC_FLUXICE_FLUXTURNCONNECTION_H_

#include <ice/FluxRtcStun.h>
#include <ice/FluxRtcSocket.h>
#include <ice/FluxIceDef.h>

#include <internal/util/fluxavinfo.h>
#include <internal/util/sys/FluxVector.h>

#include <cstdint>
#include <functional>
#include <mutex>
#include <thread>

#define Flux_Turn_Error_BadRequest 400
#define Flux_Turn_Error_Unauthoorized 401
#define Flux_Turn_Error_UnknowAttribute 420
#define Flux_Turn_Error_Nonce 438
#define Flux_Turn_Transport_Udp 0x11
#define Flux_Turn_Transport_Tcp 0x06
#define Flux_Turn_ChannelNumBase 0x4000
#define Flux_Turn_Default_Lifetime 600
#define Flux_Turn_Permission_Lifetime 300

typedef enum {
	FluxTurnNew,
	FluxTurnCredential,
	FluxTurnAllocate,
	FluxTurnPermission,
	FluxTurnBindChannel,
	FluxTurnReady,
	FluxTurnClose
} FluxTurnState;

typedef enum {
	FluxTurnNoneError,
	FluxTurnAllocateError,
	FluxTurnPermissionError,
	FluxTurnBindChannelError,
	FluxTurnRefreshError,
	FluxTurnKwnownError
} FluxTurnErrorCode;

struct FluxTurnResponseData {
	uint32_t errorCode = 0;

	int32_t lifetime = 0;
	uint32_t nonceLen = 0;
	fluxrtc::net::IpAddress address{};
	uint8_t nonce[128]{};
};

using FluxTurnReceiveCallback = std::function<void(char* data, int32_t size)>;

struct FluxTurnPeer {
	uint16_t channelNumber = 0;
	uint16_t lifetime = 0;
	fluxbool isSending = fluxfalse;
	int32_t uid = 0;
	uint32_t lifetimeOuttime = 0;
	FluxTurnState state = FluxTurnNew;
	FluxTurnReceiveCallback receive{};
	fluxrtc::net::IpAddress address{};
	fluxrtc::net::IpAddress xorAddress{};
};

struct FluxTurnSession {
	uint16_t channelNum = Flux_Turn_ChannelNumBase;

	uint16_t nonceLen = 0;
	uint16_t permissionCount = 0;

	fluxbool isStart = fluxfalse;
	fluxbool isLoop = fluxfalse;
	int32_t waitTime = 0;
	int32_t turnReqInterval = 0;
	int32_t lifetime = Flux_Turn_Default_Lifetime;
	uint32_t allocateOuttime = 0;

	FluxTurnState state = FluxTurnNew;
	FluxTurnErrorCode errorCode = FluxTurnNoneError;
	std::thread workerThread;
	std::mutex turnMutex;
	fluxbool hasRelayAddress = fluxfalse;
	FluxTurnResponseData response{};

	FluxIceServer* server = nullptr;
	FluxRtcSocket* sock = nullptr;
	void* iceSession = nullptr;

	char* icePwd = nullptr;
	fluxrtc::ByteBuffer* stream = nullptr;
	fluxrtc::net::IpAddress relayAddress{};
	char realm[128]{};
	uint8_t nonce[128]{};
	FluxStunLib stun{};
	fluxrtc::Vector<FluxTurnPeer*> peers;
};

class FluxTurnConnection {
public:
	FluxTurnConnection(void* iceSession, FluxRtcSocket* sock, int32_t localport);
	~FluxTurnConnection();

	FluxTurnConnection(const FluxTurnConnection&) = delete;
	FluxTurnConnection& operator=(const FluxTurnConnection&) = delete;
	FluxTurnConnection(FluxTurnConnection&&) = delete;
	FluxTurnConnection& operator=(FluxTurnConnection&&) = delete;

	[[nodiscard]] fluxbool isReady() const;
	[[nodiscard]] fluxbool isAllReady() const;
	[[nodiscard]] fluxbool isAllocated() const;
	int32_t sendData(int32_t uid, char* data, int32_t nb);
	int32_t addPeer(int32_t uid, FluxTurnReceiveCallback receive, fluxrtc::net::IpAddress* addr);
	int32_t removePeer(int32_t uid);
	int32_t start();
	void stop();

	FluxTurnSession session{};
};

#endif /* SRC_FLUXICE_FLUXTURNCONNECTION_H_ */
