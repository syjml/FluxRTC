//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//

#include <ice/FluxRtcSocket.h>

#include <internal/util/sys/FluxLog.h>
#include <internal/util/sys/FluxEndian.h>
#include <internal/util/fluxrtptype.h>
#include <rtc/FluxRtcSession.h>

#include <cerrno>
#include <cstdlib>
#include <cstring>

FluxRtcSocket::~FluxRtcSocket() {
	destroy();
}

int32_t FluxRtcSocket::init(FluxIpFamilyType familyType, FluxSocketProtocol protocol, int32_t localPort) {
	session.fd = -1;
	session.socketProtocol = protocol;
	session.familyType = familyType;
	session.headerLen = 0;
	session.binded = fluxfalse;
	session.income_addr = nullptr;
	session.local_addr.setAny(static_cast<uint16_t>(localPort), familyType, protocol);

	session.fd = fluxrtc::net::createSocket(familyType, protocol);
	if (session.fd == -1) {
		return fluxrtc::log::errorCode(
		    ERROR_RTC_SOCKET,
		    "create rtc socket fail,familtype=%s,protocol=%s",
		    familyType == Flux_IpFamilyType_IPV4 ? "IPV4" : "IPV6",
		    protocol == Flux_Socket_Protocol_Udp ? "UDP" : "TCP");
	}

	session.notRemoteInit = fluxtrue;
	writeHook_ = nullptr;
	return Flux_Ok;
}

void FluxRtcSocket::destroy() {
	stop();
	if (session.fd > 0) {
		fluxrtc::net::closeSocket(session.fd);
		session.fd = -1;
	}
	std::free(session.buffer);
	session.buffer = nullptr;
}

int32_t FluxRtcSocket::sendUdp(char* data, int32_t nb) {
	if (session.fd == -1 || session.notRemoteInit || data == nullptr) {
		return ERROR_RTC_SOCKET;
	}
	std::lock_guard<std::mutex> lock(session.sendMutex);
	return fluxrtc::net::sendTo(session.fd, data, nb, session.remote_addr, 0) > 0 ? Flux_Ok : ERROR_RTC_SOCKET;
}

int32_t FluxRtcSocket::sendTcp(char* data, int32_t nb) {
	if (session.fd == -1 || session.notRemoteInit || data == nullptr) {
		return ERROR_RTC_SOCKET;
	}
	int32_t nbytes = 0;
	{
		std::lock_guard<std::mutex> lock(session.sendMutex);
		nbytes = fluxrtc::net::send(session.fd, data, nb);
	}
	if (nbytes == -1) {
		fluxrtc::log::error("rtc tcp send error(%d)", nbytes);
	}
	if (nbytes != nb) {
		fluxrtc::log::error("rtc tcp send data(%d),should send data(%d)", nbytes, nb);
	}
	return nbytes == nb ? Flux_Ok : ERROR_RTC_SOCKET;
}

int32_t FluxRtcSocket::write(char* buffer, int32_t bufferLen) {
	if (writeHook_) {
		return writeHook_(buffer, bufferLen);
	}
	if (session.socketProtocol == Flux_Socket_Protocol_Udp) {
		return sendUdp(buffer, bufferLen);
	}
	return sendTcp(buffer, bufferLen);
}

int32_t FluxRtcSocket::writeTo(fluxrtc::net::IpAddress* remoteAddr, char* data, int32_t nb) {
	if (session.fd == -1 || remoteAddr == nullptr || data == nullptr) {
		return ERROR_RTC_SOCKET;
	}
	std::lock_guard<std::mutex> lock(session.sendMutex);
	return fluxrtc::net::sendTo(session.fd, data, nb, *remoteAddr, 0) > 0 ? Flux_Ok : ERROR_RTC_SOCKET;
}

int32_t FluxRtcSocket::readTcp(char* buffer, int32_t bufferLen, int32_t* nbytes) {
	while (fluxtrue) {
		const int32_t readLen = fluxrtc::net::recv(session.fd, buffer, bufferLen, 0);
		if (readLen > 0) {
			*nbytes = readLen;
			return Flux_Ok;
		} else if (readLen == -1) {
			const int32_t sockerr = GetSockError();
			if (sockerr == EINTR || sockerr == EWOULDBLOCK || sockerr == EAGAIN) {
				continue;
			}
			fluxrtc::log::error("%s, recv returned %d. GetSockError(): %d (%s)",
			                    __FUNCTION__, readLen, sockerr, std::strerror(sockerr));
			return ERROR_RTC_SOCKET;
		}
	}
	return Flux_Ok;
}

int32_t FluxRtcSocket::readUdp(char* buffer, int32_t bufferLen, int32_t* nbytes) {
	fluxrtc::net::IpAddress peer{};
	peer.setFamily(session.familyType);
	const int32_t readLen = fluxrtc::net::recvFrom(session.fd, buffer, bufferLen, peer);
	if (readLen > 0) {
		*nbytes = readLen;
		return Flux_Ok;
	} else if (readLen == -1) {
		const int32_t sockerr = GetSockError();
		if (sockerr == EINTR || sockerr == EWOULDBLOCK || sockerr == EAGAIN) {
			return ERROR_RTC_SOCKET;
		}
		fluxrtc::log::error("%s, recv returned %d. GetSockError(): %d (%s)",
		                    __FUNCTION__, readLen, sockerr, std::strerror(sockerr));
		return ERROR_RTC_SOCKET;
	}
	return Flux_Ok;
}

int32_t FluxRtcSocket::read(char* buffer, int32_t bufferLen, int32_t* nbytes) {
	if (session.socketProtocol == Flux_Socket_Protocol_Udp) {
		return readUdp(buffer, bufferLen, nbytes);
	}
	return readTcp(buffer, bufferLen, nbytes);
}

void FluxRtcSocket::runUdpLoop() {
	auto* rtcSession = static_cast<FluxRtcSession*>(session.rtcSession);
	int32_t nbytes = 0;
	char buffer[2048]{};
	fluxrtc::net::IpAddress iceServer{};
	fluxrtc::net::IpAddress src{};
	session.income_addr = &src;
	if (!session.binded && fluxrtc::net::listen(session.fd, session.local_addr) < 0) {
		fluxrtc::log::error("Udp server bind error");
		return;
	}

	session.isStart = fluxtrue;

	if (!session.notRemoteInit && session.startStunTimer) {
		session.startStunTimer();
	}

	fluxrtc::log::trace("\nrtc udp(%s) server is starting,localPort=%d",
	                    session.familyType == Flux_IpFamilyType_IPV4 ? "IPV4" : "IPV6",
	                    session.local_addr.port());

	std::memset(&src, 0, sizeof(fluxrtc::net::IpAddress));
	src.setFamily(session.familyType);

	while (session.isLoop) {
		std::memset(buffer, 0, sizeof(buffer));
		if ((nbytes = fluxrtc::net::recvFrom(session.fd, buffer, sizeof(buffer), src)) > 0) {
			if (buffer[0] == 0x01 && buffer[1] == 0x01 && session.rtcSession) {
				if (session.stunRequesting) {
					std::memset(&iceServer, 0, sizeof(fluxrtc::net::IpAddress));
					iceServer.set(rtcSession->ice.session.server.serverIp,
					              static_cast<uint16_t>(rtcSession->ice.session.server.serverPort),
					              session.familyType, session.socketProtocol);
					if (src.equalsEndpoint(iceServer)) {
						rtcSession->ice.onStunResponse(buffer, nbytes);
						continue;
					}
				} else {
					if (rtcSession->ice.session.server.serverPort == src.port()) {
						continue;
					}
				}
			}

			if (session.notRemoteInit) {
				if (!rtcSession->ice.isStunRtp(buffer, nbytes)) {
					continue;
				}
				session.remote_addr = src;
				session.notRemoteInit = fluxfalse;
				if (session.updateAddress) {
					session.updateAddress(&src);
				}
			}

			if (session.receive) {
				session.receive(buffer, nbytes);
			}
		}
	}

	fluxrtc::net::closeSocket(session.fd);
	session.fd = -1;
	session.isStart = fluxfalse;
}

void FluxRtcSocket::runTcpTurnLoop() {
	int32_t readLen = 0;
	int32_t msgLen = 0;
	int32_t msgReadLen = 0;
	int32_t msgReadBufferLen = 0;
	fluxbool recvData = fluxfalse;
	const int32_t headerLen = session.headerLen;
	char readBuffer[kRtpPacketSize]{};
	char* p = readBuffer;
	int32_t blank = 0;

	session.isStart = fluxtrue;

	if (fluxrtc::net::connect(session.fd, session.remote_addr) == -1) {
		fluxrtc::net::closeSocket(session.fd);
		session.fd = -1;
		session.isStart = fluxfalse;
		fluxrtc::log::errorCode(ERROR_SOCKET, "rtc tcp connect socket error(%d)", GetSockError());
		return;
	}

	if (!session.notRemoteInit && session.startStunTimer) {
		session.startStunTimer();
	}

	fluxrtc::log::trace("\n rtc tcp socket(%s) is starting",
	                    session.familyType == Flux_IpFamilyType_IPV4 ? "IPV4" : "IPV6");

	while (session.isLoop) {
		if (!recvData) {
			msgReadLen = (msgLen == 0) ? headerLen : msgLen;
		}
		if ((readLen = fluxrtc::net::recv(session.fd, p + msgReadBufferLen, msgReadLen, 0)) > 0) {
			if (readLen != msgReadLen) {
				msgReadLen -= readLen;
				recvData = fluxtrue;
				msgReadBufferLen += readLen;
				continue;
			}
			msgReadBufferLen = 0;
			recvData = fluxfalse;
			if (msgLen == 0) {
				if (fluxrtc::endian::getBe32(reinterpret_cast<uint8_t*>(readBuffer) + 4) == 0x2112A442) {
					msgLen = fluxrtc::endian::getBe16(reinterpret_cast<uint8_t*>(readBuffer) + 2) + 12;
					blank = 0;
				} else {
					msgLen = static_cast<int32_t>(
					    fluxrtc::endian::getBe16(reinterpret_cast<uint8_t*>(readBuffer) + 2));
					msgLen -= 4;
					blank = 4 - msgLen % 4;
					if (blank < 4) {
						msgLen += blank;
					}
				}

				if (msgLen > kRtpPacketSize) {
					fluxrtc::log::error("rtc tcp error pkt size=%d", msgLen);
					msgLen = 0;
					msgReadLen = 0;
					p = readBuffer;
					continue;
				}
				p = readBuffer + headerLen;
				continue;
			}

			if (session.receive) {
				session.receive(readBuffer, msgLen + headerLen - blank);
			}
			p = readBuffer;
			msgLen = 0;
		} else if (readLen == -1) {
			const int32_t sockerr = GetSockError();
			if (sockerr == EINTR) {
				continue;
			}
			if (sockerr == EWOULDBLOCK || sockerr == EAGAIN) {
				readLen = 0;
				continue;
			}
			fluxrtc::log::error("%s, recv returned %d. GetSockError(): %d (%s)",
			                    __FUNCTION__, readLen, sockerr, std::strerror(sockerr));
			break;
		}
	}

	fluxrtc::net::closeSocket(session.fd);
	session.fd = -1;
	session.isStart = fluxfalse;
}

void FluxRtcSocket::start() {
	if (session.isStart || session.threadStarted) {
		return;
	}

	session.isLoop = fluxtrue;
	try {
		if (session.socketProtocol == Flux_Socket_Protocol_Udp) {
			session.workerThread = std::thread([this]() { runUdpLoop(); });
			session.threadStarted = fluxtrue;
		} else if (session.socketProtocol == Flux_Socket_Protocol_Tcp) {
			session.workerThread = std::thread([this]() { runTcpTurnLoop(); });
			session.threadStarted = fluxtrue;
		}
	} catch (...) {
		session.isLoop = fluxfalse;
		fluxrtc::log::error("FluxThread::start could not start thread");
	}
}

void FluxRtcSocket::stop() {
	session.isLoop = fluxfalse;
	if (session.workerThread.joinable()) {
		session.workerThread.join();
	}
	session.threadStarted = fluxfalse;
}

void FluxRtcSocket::updateRemoteAddress(const char* remoteIp, int32_t port) {
	fluxrtc::log::trace("\nremoteIp=%s,port=%d", remoteIp, port);
	session.remote_addr.set(remoteIp, static_cast<uint16_t>(port), session.familyType, session.socketProtocol);
	session.notRemoteInit = (port == 0 ? fluxtrue : fluxfalse);
}

int32_t FluxRtcSocket::connect() {
	return fluxrtc::net::connect(session.fd, session.remote_addr);
}

int32_t FluxRtcSocket::listen() {
	if (fluxrtc::net::listen(session.fd, session.local_addr) < 0) {
		char ip[64]{};
		session.local_addr.writeIpString(ip, sizeof(ip));
		fluxrtc::log::error("Udp server (%s:%hu) bind error", ip, session.local_addr.port());
		return ERROR_RTC_SOCKET;
	}
	session.binded = fluxtrue;
	return Flux_Ok;
}
