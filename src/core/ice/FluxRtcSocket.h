//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#ifndef SRC_FLUXWEBRTC_FLUXRTCSOCKET_H_
#define SRC_FLUXWEBRTC_FLUXRTCSOCKET_H_

#include <internal/util/sys/FluxThread.h>
#include <internal/util/sys/FluxSocket.h>

#include <cstdint>
#include <functional>
#include <mutex>
#include <thread>

struct FluxRtcSocketSession {
	fluxrtc::net::SocketHandle fd = -1;

	fluxbool isStart = fluxfalse;
	fluxbool isLoop = fluxfalse;
	fluxbool threadStarted = fluxfalse;
	fluxbool notRemoteInit = fluxtrue;
	fluxbool stunRequesting = fluxfalse;
	fluxbool binded = fluxfalse;

	FluxIpFamilyType familyType = Flux_IpFamilyType_IPV4;
	FluxSocketProtocol socketProtocol = Flux_Socket_Protocol_Udp;

	int32_t headerLen = 0;

	std::thread workerThread;
	std::mutex sendMutex;

	char* buffer = nullptr;

	std::function<void(char* data, int32_t nbData)> receive{};
	std::function<void()> startStunTimer{};
	std::function<void(fluxrtc::net::IpAddress* address)> updateAddress{};

	void* rtcSession = nullptr;
	fluxrtc::net::IpAddress* income_addr = nullptr;
	fluxrtc::net::IpAddress local_addr{};
	fluxrtc::net::IpAddress remote_addr{};
};

class FluxRtcSocket {
public:
	using WriteHook = std::function<int32_t(char* data, int32_t nb)>;

	FluxRtcSocket() = default;
	~FluxRtcSocket();

	FluxRtcSocket(const FluxRtcSocket&) = delete;
	FluxRtcSocket& operator=(const FluxRtcSocket&) = delete;
	FluxRtcSocket(FluxRtcSocket&&) = delete;
	FluxRtcSocket& operator=(FluxRtcSocket&&) = delete;

	int32_t init(FluxIpFamilyType familyType, FluxSocketProtocol protocol, int32_t localPort);
	void destroy();

	void updateRemoteAddress(const char* remoteIp, int32_t port);
	int32_t listen();
	void start();
	void stop();
	int32_t connect();

	int32_t write(char* buffer, int32_t bufferLen);
	int32_t writeTo(fluxrtc::net::IpAddress* remoteAddr, char* data, int32_t nb);
	int32_t read(char* buffer, int32_t bufferLen, int32_t* nbytes);

	void setWriteHook(WriteHook hook) { writeHook_ = std::move(hook); }

	FluxRtcSocketSession session{};

private:
	int32_t sendUdp(char* data, int32_t nb);
	int32_t sendTcp(char* data, int32_t nb);
	int32_t readUdp(char* buffer, int32_t bufferLen, int32_t* nbytes);
	int32_t readTcp(char* buffer, int32_t bufferLen, int32_t* nbytes);

	void runUdpLoop();
	void runTcpTurnLoop();

	WriteHook writeHook_ = nullptr;
};

#endif /* SRC_FLUXWEBRTC_FLUXRTCSOCKET_H_ */
