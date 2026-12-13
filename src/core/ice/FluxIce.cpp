//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//

#include <ice/FluxIce.h>

#include <internal/util/fluxavinfo.h>

#include <internal/util/sys/FluxLog.h>
#include <internal/util/sys/FluxThread.h>
#include <internal/util/sys/FluxMath.h>
#include <internal/util/sys/FluxSocket.h>
#include <internal/util/sys/FluxEndian.h>
#include <internal/util/sys/FluxString.h>
#include <rtc/FluxRtcSession.h>

#include <cstdlib>
#include <cstring>

FluxIce::~FluxIce() {
	destroy();
}

void FluxIce::init(void* rtcSession, FluxPeerInfo* peerInfo, FluxPeerCallback* callback,
                   FluxTurnReceiveCallback receive, FluxTurnStartCallback turnStart) {
	if (initialized_) {
		destroy();
	}

	session.uid = peerInfo->uid;
	session.turnUid = 0;

	session.rtcSession = rtcSession;
	session.receive = std::move(receive);
	session.turnStart = std::move(turnStart);
	session.agent.destroy();
	session.candidateType = static_cast<FluxIceCandidateType>(peerInfo->rtc.iceCandidateType);
	session.iceState = FluxIceNew;
	session.gatherState = FluxIceGatherNew;
	session.remoteIceMode = FluxIceModeFull;
	session.gatherCandidateType = FluxIceHost;
	session.sdpWithCandidate = fluxfalse;
	session.isTurnAllocated = fluxfalse;
	session.isTurnReady = fluxfalse;
	session.isPaired = fluxfalse;
	session.localPort = peerInfo->rtc.rtcLocalPort;
	session.rtcSocketProtocol = static_cast<FluxSocketProtocol>(peerInfo->rtc.rtcSocketProtocol);
	session.turnSocketProtocol = static_cast<FluxSocketProtocol>(peerInfo->rtc.turnSocketProtocol);

	session.callback.onIceStateChange = callback->iceCallback.onIceStateChange;
	session.callback.onConnectionStateChange = callback->iceCallback.onConnectionStateChange;
	session.callback.onIceCandidate = callback->iceCallback.onIceCandidate;
	session.callback.onIceGatheringState = callback->iceCallback.onIceGatheringState;

	session.server.familyType = peerInfo->familyType;
	session.server.serverPort = peerInfo->rtc.iceServerPort;
	std::strcpy(session.server.serverIp, peerInfo->rtc.iceServerIP);
	std::strcpy(session.server.username, peerInfo->rtc.iceUserName);
	std::strcpy(session.server.password, peerInfo->rtc.icePassword);

	session.stunData.data = nullptr;
	session.stunData.nb = 0;

	initialized_ = true;
}

void FluxIce::destroy() {
	if (!initialized_) {
		return;
	}
	initialized_ = false;

	session.turnconn.reset();

	session.agent.destroy();

	std::free(session.stunData.data);
	session.stunData.data = nullptr;
	session.stunData.nb = 0;
}

void FluxIce::onIceStateChange(FluxIceCandidateState iceState) {
	if (session.callback.onIceStateChange) {
		session.callback.onIceStateChange(session.uid, iceState);
	}
}

int32_t FluxIce::onStunResponse(char* data, int32_t nb) {
	int32_t err = Flux_Ok;
	FluxStunPacket request{};
	auto* rtcSession = static_cast<FluxRtcSession*>(session.rtcSession);

	if ((err = session.stun.decode(&request, data, nb)) != Flux_Ok) {
		fluxrtc::log::error("decode stun packet failed");
		return ERROR_RTC_ICE_STUN;
	}
	if (request.message_type == StunBindingSuccessResponse) {
		session.server.stunAddress = request.address;
		if (rtcSession) {
			rtcSession->context.sock->session.stunRequesting = fluxfalse;
		}
		session.server.stunRequestOk = fluxtrue;
	}
	return err;
}

int32_t FluxIce::stunRequest(FluxIceServer* server) {
	int32_t err = Flux_Ok;
	int32_t waitTime = 0;
	auto* rtcSession = static_cast<FluxRtcSession*>(session.rtcSession);
	FluxRtcSocket* sock = rtcSession->context.sock;
	fluxrtc::ByteBuffer buf;
	fluxrtc::net::IpAddress stunServerAddress{};
	char tmp[1024]{};
	char pwd[33]{};

	stunServerAddress.set(server->serverIp, static_cast<uint16_t>(server->serverPort),
	                      server->familyType, session.rtcSocketProtocol);
	buf.reset(tmp, sizeof(tmp));
	fluxrtc::str::fillRandomAlphaNum(pwd, 32);
	FluxRtcStun::encodeStunServer(&buf, server->username, pwd);

	if ((err = sock->writeTo(&stunServerAddress, buf.data(), buf.pos())) != Flux_Ok) {
		fluxrtc::log::error("stun server request fail");
		rtcSession->context.sock->session.stunRequesting = fluxfalse;
		return err;
	}

	while (rtcSession->context.sock->session.stunRequesting && waitTime <= 500) {
		fluxrtc::thread::sleepMillis(2);
		waitTime++;
		if (waitTime % 25 == 0) {
			std::memset(tmp, 0, sizeof(tmp));
			buf.reset(tmp, sizeof(tmp));
			FluxRtcStun::encodeStunServer(&buf, server->username, pwd);
			if ((err = sock->writeTo(&stunServerAddress, buf.data(), buf.pos())) != Flux_Ok) {
				fluxrtc::log::error("stun server request fail");
				rtcSession->context.sock->session.stunRequesting = fluxfalse;
				return err;
			}
		}
	}

	if (waitTime > 500) {
		err = ERROR_RTC_STUN;
	}

	rtcSession->context.sock->session.stunRequesting = fluxfalse;
	return err;
}

int32_t FluxIce::requestStunServer() {
	int32_t err = Flux_Ok;
	auto* rtcSession = static_cast<FluxRtcSession*>(session.rtcSession);
	if (session.candidateType == FluxIceHost) {
		return ERROR_RTC_STUN;
	}

	rtcSession->context.sock->session.stunRequesting = fluxtrue;
	if ((err = stunRequest(&session.server)) != Flux_Ok) {
		return fluxrtc::log::errorCode(err, "stun request fail!");
	}

	return err;
}

int32_t FluxIce::onStunRtp(char* data, int32_t len) {
	int32_t err = Flux_Ok;
	FluxStunPacket request{};
	if (data == nullptr) {
		return ERROR_RTC_ICE_STUN;
	}

	auto* rtcSession = static_cast<FluxRtcSession*>(session.rtcSession);

	if ((err = session.stun.decode(&request, data, len)) != Flux_Ok) {
		fluxrtc::log::error("decode stun packet failed");
		return ERROR_RTC_ICE_STUN;
	}

	if (request.message_type == StunBindingRequest) {
		fluxrtc::net::IpAddress* ipAddress = nullptr;
		if (session.remoteIceMode == FluxIceModeLite || session.gatherCandidateType == FluxIceRelayed) {
			ipAddress = &rtcSession->context.sock->session.remote_addr;
		} else if (rtcSession->context.sock->session.income_addr) {
			ipAddress = rtcSession->context.sock->session.income_addr;
		} else {
			ipAddress = &rtcSession->context.sock->session.remote_addr;
		}

		if ((err = session.stun.createResponseStunPacket(
		         &request, ipAddress, rtcSession->context.peerInfo->familyType, session.rtcSession)) != Flux_Ok) {
			fluxrtc::log::error("create response stun packet failed");
		}

		if (!session.isPaired && rtcSession->isControlled && session.agent.isInitialized()) {
			session.agent.onServerStun(&request);
			if (session.isPaired) {
				session.agent.stopConnectivity();
				session.agent.stopGather();
			}
		}
		return err;
	}

	if (request.message_type == StunBindingSuccessResponse) {
		if (session.iceState == FluxIceNew) {
			session.iceState = FluxIceSuccess;
			onIceStateChange(FluxIceSuccess);
		}

		if (session.remoteIceMode == FluxIceModeLite) {
			return err;
		}

		if (!session.isPaired && !rtcSession->isControlled && session.agent.isInitialized()) {
			session.agent.onStun(&request);
			if (session.isPaired) {
				session.agent.stopConnectivity();
				session.agent.stopGather();
			}
		}
	}

	return err;
}

fluxbool FluxIce::isStunRtp(const char* data, int32_t len) const {
	if (data == nullptr || len < 2) {
		return fluxfalse;
	}
	auto* rtcSession = static_cast<FluxRtcSession*>(session.rtcSession);
	if (rtcSession == nullptr) {
		return fluxfalse;
	}

	if (session.gatherCandidateType == FluxIceRelayed) {
		return fluxtrue;
	}

	if (rtcSession->isControlled && data[0] == 0x00 && data[1] == 0x01) {
		return fluxtrue;
	}

	if (!rtcSession->isControlled && data[0] == 0x01 && data[1] == 0x01) {
		return fluxtrue;
	}

	return fluxfalse;
}

void FluxIce::setRequestStunData(const char* data, int32_t nb) {
	if (data == nullptr || nb <= 0) {
		return;
	}
	std::free(session.stunData.data);
	session.stunData.data = nullptr;
	session.stunData.data = static_cast<char*>(std::calloc(1, static_cast<size_t>(nb)));
	std::memcpy(session.stunData.data, data, static_cast<size_t>(nb));
	session.stunData.nb = nb;
}

int32_t FluxIce::sendRequestStun() {
	int32_t err = Flux_Ok;
	auto* rtcSession = static_cast<FluxRtcSession*>(session.rtcSession);
	if (rtcSession == nullptr) {
		return ERROR_RTC_STUN;
	}

	if (session.stunData.data &&
	    (err = rtcSession->context.sock->write(session.stunData.data, session.stunData.nb)) != Flux_Ok) {
		fluxrtc::log::errorCode(ERROR_RTC_STUN, "send stun fail!");
	}
	return err;
}

void FluxIce::ensureAgent() {
	if (!session.agent.isInitialized()) {
		session.agent.init(&session);
	}
}

int32_t FluxIce::addIceCandidate(char* candidateStr) {
	if (candidateStr == nullptr) {
		return ERROR_RTC_ICE;
	}
	ensureAgent();
	return session.agent.addRemoteCandidate(candidateStr);
}

int32_t FluxIce::addSdpCandidate(FluxCandidate* candidate) {
	if (candidate == nullptr) {
		return ERROR_RTC_ICE;
	}
	ensureAgent();
	return session.agent.addRemoteSdpCandidate(candidate);
}

int32_t FluxIce::addIceCandidate2(fluxrtc::net::IpAddress* ip) {
	if (ip == nullptr) {
		return ERROR_RTC_ICE;
	}
	ensureAgent();
	return session.agent.addRemoteCandidate2(ip);
}

int32_t FluxIce::startIceAgent() {
	ensureAgent();
	session.agent.startConnectivity();

	if (session.sdpWithCandidate && session.remoteIceMode == FluxIceModeLite) {
		return Flux_Ok;
	}

	session.agent.startGather();
	return Flux_Ok;
}
