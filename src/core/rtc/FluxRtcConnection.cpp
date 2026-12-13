//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#include <ice/FluxRtcSocket.h>
#include <ice/FluxRtcStun.h>

#include <rtc/FluxRtcRtcp.h>
#include <rtc/FluxRtcConnection.h>

#include <rtc/FluxBandwidth.h>
#include <rtc/FluxPull.h>
#include <rtc/FluxPushStream.h>

#include <rtp/FluxRtcpCompound.h>

#include <internal/util/sys/FluxLog.h>
#include <internal/util/sys/FluxSRtp.h>
#include <internal/util/sys/FluxSsrc.h>

#include <sdp/FluxSdp.h>

#include <chrono>
#include <cstdlib>
#include <cstring>

FluxRtcConnection::FluxRtcConnection(FluxPeerInfo* peerInfo, FluxPeerCallback* peerCallback) {
	if (peerInfo == nullptr || peerCallback == nullptr) {
		return;
	}

	session_ = std::make_unique<FluxRtcSession>();
	session_->context.init();
	session_->ice.init(
	    session_.get(), peerInfo, peerCallback,
	    [this](char* data, int32_t size) {
		    if (data != nullptr) {
			    receive(data, size);
		    }
	    },
	    [this]() { handleTurnStart(); });
	session_->rtcp_compound.init();

	session_->context.peerCallback = peerCallback;
	session_->context.peerInfo = peerInfo;

	session_->context.sock->session.receive = [this](char* data, int32_t nbData) {
		receive(data, nbData);
	};
	session_->context.sock->session.startStunTimer = [this]() { startStunTimer(); };
	session_->context.sock->session.updateAddress = [this](fluxrtc::net::IpAddress* address) {
		if (address != nullptr) {
			updateAddress(address);
		}
	};
}

FluxRtcConnection::~FluxRtcConnection() {
	if (!session_) {
		return;
	}

	session_->activeState = fluxfalse;
	session_->tm_1s.reset();
	session_->tm_100ms.reset();

	// Stop network receive thread before freeing push/play/ice/datachannel sessions.
	if (session_->context.sock &&
	    (session_->context.sock->session.isStart || session_->context.sock->session.threadStarted)) {
		session_->context.sock->stop();
	}

	session_->push.reset();
	session_->play.reset();

#if Flux_Enable_Datachannel
	session_->datachannel.reset();
#endif

	session_->ice.destroy();
	session_->context.destroy();

	session_->playRtpBuffer.reset();
	session_->rtcp_compound.clear();
	session_.reset();
}

void FluxRtcConnection::setConnectionState(FluxRtcConnectionState state) noexcept {
	if (session_) {
		session_->context.state = state;
	}
}

FluxRtcConnectionState FluxRtcConnection::connectionState() const noexcept {
	return session_ ? session_->context.state : Flux_Conn_State_New;
}

FluxIceCandidateType FluxRtcConnection::iceCandidateType() const noexcept {
	return session_ ? session_->ice.session.candidateType : FluxIceHost;
}

void FluxRtcConnection::onConnectionStateChange(FluxRtcConnectionState state) {
	if (!session_) {
		return;
	}
	if (session_->context.peerCallback && session_->context.peerCallback->iceCallback.onConnectionStateChange) {
		session_->context.peerCallback->iceCallback.onConnectionStateChange(
		    session_->context.peerInfo->uid,
		    state);
	}
}

void FluxRtcConnection::close() {
	if (!session_) {
		return;
	}
#if Flux_Enable_Dtls
	session_->context.dtls->session.isSendAlert = fluxtrue;

	if (session_->context.dtls && !session_->context.dtls->session.isRecvAlert &&
	    session_->context.dtls->isInitialized()) {
		session_->context.dtls->sendDtlsAlert();
	}
#else
	if (session_->isControlled == 0) {
		char alerts[15]{};
		alerts[0] = 30;
		for (int i = 0; i < 5; i++) {
			fluxrtc::thread::sleepMillis(20);
			if (flux_rtc_sendData(session_->context.sock, alerts, 15) != Flux_Ok) {
				fluxrtc::log::error("send error");
			}
		}
	}
#endif
	session_->context.state = Flux_Conn_State_Closed;
	onConnectionStateChange(Flux_Conn_State_Closed);
}

void FluxRtcConnection::doTimerTask(int32_t taskId) {
	if (!session_ || session_->context.state != Flux_Conn_State_Connected) {
		return;
	}

	if (!session_->isControlled && taskId == 1) {
		if (session_->ice.sendRequestStun() == Flux_Ok) {
			if (session_->context.state == Flux_Conn_State_New) {
				session_->context.state = Flux_Conn_State_Connecting;
				onConnectionStateChange(Flux_Conn_State_Connecting);
			}
		}
	}

	if (session_->startRecv && session_->play) {
		if (taskId == 1) {
			if (session_->play->sendRtcpRr(&session_->context)) {
				fluxrtc::log::error("RTCP Error:RR err ");
			}
#if Flux_Enable_RtcpXr
			if (session_->context.streamConfig->streamOptType == FluxRecvonly &&
			    session_->play->sendRtcpXrRrtr(&session_->context)) {
				fluxrtc::log::error("RTCP Error:XR err ");
			}
#endif
		}

		if (taskId == 100) {
#if Flux_Enable_TWCC
			if (session_->play->sendPeriodicTwcc(&session_->context)) {
				fluxrtc::log::error("RTCP Error:send twcc err ");
			}
#endif
		}
	}

	if (session_->push && taskId == 1) {
		if (session_->push->sendRtcpSr(&session_->context)) {
			fluxrtc::log::error("send rtcp sr Error ");
		}
		if (session_->push->checkBandwidth(&session_->context)) {
			fluxrtc::log::error("check bandwidth Error ");
		}
		if (session_->push->checkTwcc(&session_->context)) {
			fluxrtc::log::error("check twcc Error ");
		}
#if Flux_Enable_RTC_Video
		if (session_->play && session_->play->videoTrack() && session_->context.stats.recvStats.video.rtt > 0) {
			session_->play->updateRtt(&session_->context,
			                          session_->play->videoTrack()->session.track.ssrc,
			                          session_->context.stats.recvStats.video.rtt);
		}
#endif
	}
}

void FluxRtcConnection::initPlay() {
	if (!session_ || session_->play) {
		return;
	}
	if (session_->context.videoDirection == FluxRecvonly || session_->context.videoDirection == FluxSendrecv ||
	    session_->context.audioDirection == FluxRecvonly || session_->context.audioDirection == FluxSendrecv) {
		if (!session_->playRtpBuffer) {
			session_->playRtpBuffer = std::make_unique<FluxRtpBuffer>(1500, kRtpPacketSize);
		}
		if (!session_->play) {
			session_->play = std::make_unique<FluxRtcPull>(&session_->context, session_->playRtpBuffer.get());
		}
	}
}

void FluxRtcConnection::initSession() {
	if (!session_ || session_->isInited) {
		return;
	}

	session_->isSendDtls = fluxfalse;
	session_->sessionTimeout = session_->context.peerInfo->rtc.sessionTimeout;

	session_->tm_1s = std::make_unique<fluxrtc::PeriodicTimer>(
	    std::chrono::milliseconds(1000), [this] { doTimerTask(1); });
	session_->tm_100ms = std::make_unique<fluxrtc::PeriodicTimer>(
	    std::chrono::milliseconds(100), [this] { doTimerTask(100); });

	session_->startRecv = 0;

#if Flux_Enable_Dtls
	session_->context.dtls->init(session_->isControlled);
	session_->context.dtls->session.sslCallback = &session_->context.peerCallback->sslCallback;
	session_->context.dtls->session.uid = session_->context.peerInfo->uid;
#endif

	if (session_->isControlled) {
		initPlay();
	}

	if (session_->context.videoDirection == FluxSendonly || session_->context.videoDirection == FluxSendrecv ||
	    session_->context.audioDirection == FluxSendonly || session_->context.audioDirection == FluxSendrecv) {
		if (!session_->push) {
			session_->push = std::make_unique<FluxRtcPush>(session_->context.audioSsrc, session_->context.videoSsrc);
		}
	}
#if Flux_Enable_Dtls
#if Flux_Enable_Datachannel
	if (session_->enableDatachannel && !session_->datachannel) {
		session_->datachannel = std::make_unique<FluxDatachannel>(&session_->context);
	}
#endif
#endif
	session_->activeState = fluxtrue;
	session_->isInited = fluxtrue;
}

int32_t FluxRtcConnection::onRtcpFeedbackTwcc(FluxRtcpCommon* rtcp) {
#if Flux_Enable_TWCC
	session_->context.twcc.decode(rtcp);
#else
	(void)rtcp;
#endif
	return Flux_Ok;
}

int32_t FluxRtcConnection::onRtcpFeedbackRemb(FluxRtcpCommon* /*rtcp*/) {
	return Flux_Ok;
}

int32_t FluxRtcConnection::dispatchRtcp(FluxRtcpCommon* rtcp) {
	int32_t err = Flux_Ok;
	const uint16_t rtcpType = rtcp->header.type;

	if (FluxRtcpType_rtpfb == rtcpType && 15 == rtcp->header.rc) {
		return onRtcpFeedbackTwcc(rtcp);
	}

	if (FluxRtcpType_psfb == rtcpType && 15 == rtcp->header.rc) {
		return onRtcpFeedbackRemb(rtcp);
	}

	if (FluxRtcpType_rr == rtcpType && rtcp->rb->ssrc == 0) {
		return err;
	}

	if (session_->push &&
	    Flux_Ok != (err = session_->push->onRtcp(&session_->context, rtcp))) {
		return fluxrtc::log::errorCode(err, "handle publish rtcp");
	}

	if (session_->play &&
	    Flux_Ok != (err = session_->play->onRtcp(&session_->context, rtcp))) {
		return fluxrtc::log::errorCode(err, "handle play rtcp");
	}

	return err;
}

void FluxRtcConnection::startStunTimer() {
	if (session_ && session_->tm_1s && !session_->tm_1s->isRunning()) {
		session_->tm_1s->start();
	}
}

void FluxRtcConnection::startTimers() {
	if (!session_) {
		return;
	}
	if (session_->tm_1s && !session_->tm_1s->isRunning()) {
		session_->tm_1s->start();
	}
#if Flux_Enable_TWCC
	const bool receiving =
	    session_->context.videoDirection == FluxRecvonly || session_->context.videoDirection == FluxSendrecv ||
	    session_->context.audioDirection == FluxRecvonly || session_->context.audioDirection == FluxSendrecv;
	if (session_->context.twccId > 0 && receiving && session_->tm_100ms && !session_->tm_100ms->isRunning()) {
		session_->tm_100ms->start();
	}
#endif
}

int32_t FluxRtcConnection::onRtcp(char* data, int32_t nbData) {
	int32_t err = Flux_Ok;
	int32_t nbUnprotectedBuf = nbData;
	char* unprotectedBuf = data;
	fluxrtc::ByteBuffer buffer;

#if Flux_Enable_Dtls
	if ((err = session_->context.srtp->unprotectRtcp(data, &nbUnprotectedBuf)) != Flux_Ok) {
		if (err == srtp_err_status_replay_fail) {
			return Flux_Ok;
		}
		return fluxrtc::log::errorCode(err, "rtcp unprotect");
	}
#endif

	buffer.reset(unprotectedBuf, nbUnprotectedBuf);

	if (Flux_Ok != (err = session_->rtcp_compound.decode(buffer))) {
		return fluxrtc::log::errorCode(err, "decode rtcp plaintext=%u", nbUnprotectedBuf);
	}

	for (FluxRtcpCommon& rtcp : session_->rtcp_compound.rtcpVector) {
		err = dispatchRtcp(&rtcp);
		if (Flux_Ok != err) {
			const int32_t nbDataItem = rtcp.nb_data;
			const uint8_t rc = rtcp.header.rc;
			const uint8_t type = rtcp.header.type;
			const uint32_t ssrc = rtcp.ssrc;
			session_->rtcp_compound.clear();
			return fluxrtc::log::errorCode(err, "cipher=%u, plaintext=%u,  rtcp=(%u,%u,%u,%u)",
			                               nbData, nbUnprotectedBuf, nbDataItem, rc, type, ssrc);
		}
	}
	session_->rtcp_compound.clear();
	return err;
}

fluxbool FluxRtcConnection::isAlive() const {
	if (!session_ || session_->context.state != Flux_Conn_State_Connected) {
		return fluxfalse;
	}
	return session_->lastStunTime + session_->sessionTimeout > fluxrtc::time::uptimeMicros();
}

void FluxRtcConnection::startUdp() {
	initSession();
}

int32_t FluxRtcConnection::onVideo(const std::shared_ptr<const fluxrtc::detail::PacketBatch>& videoBatch) {
#if Flux_Enable_RTC_Video
#if Flux_Enable_Dtls
	if (!session_ || !videoBatch || session_->context.state != Flux_Conn_State_Connected ||
	    session_->context.dtls->session.state != FluxDtlsStateClientDone) {
		return Flux_Ok;
	}
#else
	if (!session_ || !videoBatch || session_->context.state != Flux_Conn_State_Connected) {
		return Flux_Ok;
	}
#endif
	if (session_->push) {
		return session_->push->onVideo(&session_->context, videoBatch);
	}
#else
	(void)videoBatch;
#endif
	return Flux_Ok;
}

int32_t FluxRtcConnection::onAudio(const std::shared_ptr<const fluxrtc::detail::PacketBatch>& audioBatch) {
#if Flux_Enable_Dtls
	if (!session_ || session_->context.state != Flux_Conn_State_Connected ||
	    session_->context.dtls->session.state != FluxDtlsStateClientDone || !audioBatch) {
		return Flux_Ok;
	}
#else
	if (!session_ || session_->context.state != Flux_Conn_State_Connected || !audioBatch) {
		return Flux_Ok;
	}
#endif
#if Flux_Enable_RTC_Audio
	if (session_->push) {
		return session_->push->onAudio(&session_->context, audioBatch);
	}
#endif
	return Flux_Ok;
}

int32_t FluxRtcConnection::onMessage(FluxFrame* frame) {
#if Flux_Enable_Dtls
#if Flux_Enable_Datachannel
	if (!session_ || frame == nullptr || session_->context.state != Flux_Conn_State_Connected ||
	    session_->context.dtls->session.isRecvAlert ||
	    session_->context.dtls->session.state != FluxDtlsStateClientDone) {
		return Flux_Ok;
	}

	if (session_->datachannel) {
		session_->datachannel->sendMessage(frame);
	}
#else
	(void)frame;
#endif
#else
	(void)frame;
#endif
	return Flux_Ok;
}

int32_t FluxRtcConnection::notify(FluxRtcMessageType mess) {
#if Flux_Enable_RTC_Video
	if (!session_ || !session_->play || session_->play->videoTrack() == nullptr) {
		return ERROR_RTC_CALLBACK;
	}

	FluxPullTrackVideo* videotrack = session_->play->videoTrack();
	if (mess == FluxRTC_Decoder_Error) {
		videotrack->setRequestKeyframeState(fluxfalse);
		return flux_send_rtcp_fb_pli(&session_->context, videotrack->session.track.ssrc);
	}
#else
	(void)mess;
#endif
	return Flux_Ok;
}

int32_t FluxRtcConnection::sendRequestPli() {
	return notify(FluxRTC_Decoder_Error);
}

void FluxRtcConnection::receive(char* data, int32_t size) {
	if (!session_ || !session_->activeState || data == nullptr || size <= 0) {
		return;
	}

	uint8_t bt = static_cast<uint8_t>(data[0]);
	session_->lastStunTime = fluxrtc::time::uptimeMicros();

	// RTP / RTCP
	if (bt > 127 && bt < 192 && size > 12) {
		bt = static_cast<uint8_t>(data[1]);
		if (bt >= 192 && bt <= 223) {
			onRtcp(data, size);
			return;
		}
		session_->startRecv = 1;
		if (session_->play) {
			session_->play->onRtp(&session_->context, data, size);
		}
		return;
	}

	// STUN
	if (bt == 0x00 || bt == 0x01) {
		const int32_t err = session_->ice.onStunRtp(data, size);
		if (err != Flux_Ok) {
			if (err == ERROR_RTC_ICE_STUN) {
				session_->context.state = Flux_Conn_State_Failed;
				onConnectionStateChange(Flux_Conn_State_Failed);
			}
			return;
		}

		if (!session_->isControlled && bt == 0x01 && size > 1 && data[1] == 0x01 &&
		    session_->ice.session.iceState == FluxIceSuccess) {
#if Flux_Enable_Dtls
			if (!session_->isSendDtls) {
				if (session_->context.dtls->startHandShake()) {
					fluxrtc::log::error("dtls start handshake failed!");
				}
				session_->isSendDtls = fluxtrue;
			}
#else
			if (session_->context.state == Flux_Conn_State_Connecting) {
				goto client_success;
			}
#endif
		}
		return;
	}

	// DTLS
	if (bt > 19 && bt < 64) {
#if Flux_Enable_Dtls
		if (session_->context.dtls == nullptr) {
			return;
		}
#if Flux_Enable_Datachannel
		FluxDatachannel* dc = session_->datachannel.get();
#else
		FluxDatachannel* dc = nullptr;
#endif
		if (session_->context.dtls->processData(dc, data, size) == Flux_Ok &&
		    session_->context.state == Flux_Conn_State_Connecting) {
			if (session_->isControlled) {
				if (session_->ice.session.iceState == FluxIceNew) {
					session_->ice.session.iceState = FluxIceSuccess;
					session_->ice.onIceStateChange(FluxIceSuccess);
				}
				if (session_->context.dtls->session.handshake_done) {
					session_->context.state = Flux_Conn_State_Connected;
					onConnectionStateChange(Flux_Conn_State_Connected);
					startTimers();
				}
				return;
			} else if (session_->context.dtls->session.state == FluxDtlsStateClientDone) {
				goto client_success;
			}
		}
		return;
#else
		if (session_->isControlled) {
			void* context = session_->context.streamConfig->sslCallback.context;
			session_->context.streamConfig->sslCallback.sslAlert(
			    context, session_->context.streamConfig->uid, "warning", "CN");
		}
#endif
	}
	return;

client_success:
	if (session_->context.state == Flux_Conn_State_Connecting) {
		session_->context.state = Flux_Conn_State_Connected;
		onConnectionStateChange(Flux_Conn_State_Connected);
		startTimers();
		if (session_->context.peerCallback->rtcCallback.sendRequest) {
			session_->context.peerCallback->rtcCallback.sendRequest(
			    session_->context.peerInfo->uid, 0, Flux_Req_Connected);
		}
	}
}

void FluxRtcConnection::updateCandidateAddress(char* remoteIp, int32_t port) {
	if (!session_ || remoteIp == nullptr) {
		return;
	}
	session_->context.sock->updateRemoteAddress(remoteIp, port);
}

void FluxRtcConnection::handleTurnStart() {
	if (!session_) {
		return;
	}
	session_->context.sock->setWriteHook([this](char* data, int32_t nb) -> int32_t {
		if (!session_ || data == nullptr) {
			return ERROR_RTC_SOCKET;
		}
		if (FluxTurnConnection* turn = session_->ice.session.turnconn.get()) {
			return turn->sendData(session_->ice.session.turnUid, data, nb);
		}
		return ERROR_RTC_TURN;
	});
	startUdp();
	startStunTimer();
}

int32_t FluxRtcConnection::createOffer(char** psdp) {
	if (!session_) {
		return ERROR_RTC_CONNECT;
	}
	const int32_t localport = session_->context.peerInfo->rtc.rtcLocalPort;
	return fluxrtc::sdp::genLocalSdp(session_.get(), localport, psdp,
	                                 session_->context.audioDirection, session_->context.videoDirection,
	                                 FluxIceModeFull);
}

int32_t FluxRtcConnection::createAnswer(char* answer) {
	if (!session_ || answer == nullptr) {
		return ERROR_RTC_CONNECT;
	}

	session_->context.peerInfo->rtc.isControlled = fluxtrue;
	session_->isControlled = fluxtrue;

	const int32_t localport = session_->context.peerInfo->rtc.rtcLocalPort;
	return fluxrtc::sdp::genLocalSdpBuffer(session_.get(), localport, answer,
	                                       session_->context.audioDirection, session_->context.videoDirection,
	                                       FluxIceModeFull);
}

int32_t FluxRtcConnection::setRemoteDescription(char* sdpstr) {
	int32_t err = Flux_Ok;
	if (!session_ || sdpstr == nullptr) {
		return ERROR_RTC_PEERCONNECTION;
	}

	session_->isControlled = session_->context.peerInfo->rtc.isControlled;
	FluxSdp sdp;

	if ((err = sdp.parse(sdpstr)) != Flux_Ok) {
		fluxrtc::log::error("sdp parse error!");
	}

	if (err == Flux_Ok && (err = fluxrtc::sdp::parseRemoteSdp(session_.get(), sdp)) != Flux_Ok) {
		fluxrtc::log::error("parseRemoteSdp error!");
	}

	if (!session_->isControlled) {
		initPlay();
	}

	session_->ice.session.stun.createRequestStunPacket(session_.get(), session_->ice.session.remoteIcePwd);
	return err;
}

int32_t FluxRtcConnection::setLocalDescription(char* sdp) {
	int32_t err = Flux_Ok;
	if (!session_ || sdp == nullptr) {
		return ERROR_RTC_PEERCONNECTION;
	}

	if (session_->iceInited) {
		return err;
	}

	err = session_->context.sock->init(
	    session_->context.peerInfo->familyType,
	    static_cast<FluxSocketProtocol>(session_->context.peerInfo->rtc.rtcSocketProtocol),
	    session_->context.peerInfo->rtc.rtcLocalPort);
	while (fluxtrue) {
		if (session_->context.sock->listen() == Flux_Ok) {
			break;
		}
		++session_->context.peerInfo->rtc.rtcLocalPort;
		session_->context.sock->session.local_addr.setPort(
		    static_cast<uint16_t>(session_->context.peerInfo->rtc.rtcLocalPort));
		if (session_->context.peerInfo->rtc.rtcLocalPort > 65000) {
			session_->context.peerInfo->rtc.rtcLocalPort = 15000;
		}
	}
	fluxrtc::log::trace("\nstartRtc,port=%d", session_->context.peerInfo->rtc.rtcLocalPort);
	if (err != Flux_Ok) {
		return fluxrtc::log::errorCode(err, "setLocalDescription error!");
	}

	session_->context.sock->session.rtcSession = session_.get();
	startUdp();
	session_->context.sock->start();

	session_->ice.startIceAgent();

	if (session_->context.state == Flux_Conn_State_New) {
		session_->context.state = Flux_Conn_State_Connecting;
		onConnectionStateChange(Flux_Conn_State_Connecting);
	}
	session_->iceInited = fluxtrue;
	return err;
}

fluxbool FluxRtcConnection::isConnected() const {
	if (!session_) {
		return fluxfalse;
	}
	return session_->context.state == Flux_Conn_State_Connected;
}

int32_t FluxRtcConnection::addIceCandidate(char* candidateStr) {
	if (!session_ || candidateStr == nullptr) {
		return ERROR_RTC_ICE;
	}
	return session_->ice.addIceCandidate(candidateStr);
}

void FluxRtcConnection::updateAddress(fluxrtc::net::IpAddress* address) {
	if (!session_ || address == nullptr) {
		return;
	}
	session_->ice.addIceCandidate2(address);
}

int32_t FluxRtcConnection::createDataChannel() {
	if (!session_) {
		return ERROR_RTC_CONNECT;
	}
#if Flux_Enable_Datachannel
	session_->enableDatachannel = fluxtrue;
	if (!session_->datachannel) {
		session_->datachannel = std::make_unique<FluxDatachannel>(&session_->context);
	}
#endif
	return Flux_Ok;
}

int32_t FluxRtcConnection::addAudioTrack(FluxAudioCodec codec) {
	if (!session_) {
		return ERROR_RTC_CONNECT;
	}

	session_->context.audioEncodeCodec = codec;
	session_->context.enableAudioTrack = fluxtrue;

	switch (codec) {
	case Flux_AED_OPUS:
		session_->context.audioPayloadType = FluxOpusPayloadType;
		break;
	case Flux_AED_PCMU:
		session_->context.audioPayloadType = FluxPcmuPayloadType;
		break;
	case Flux_AED_PCMA:
		session_->context.audioPayloadType = FluxPcmaPayloadType;
		break;
	default:
		break;
	}

	return Flux_Ok;
}

int32_t FluxRtcConnection::addVideoTrack(FluxVideoCodec codec) {
	if (!session_) {
		return ERROR_RTC_CONNECT;
	}

	session_->context.videoEncodeCodec = codec;
	session_->context.enableVideoTrack = fluxtrue;
	return Flux_Ok;
}

int32_t FluxRtcConnection::addTransceiver(FluxMediaTrack media, FluxRtcDirection direction) {
	if (!session_) {
		return ERROR_RTC_CONNECT;
	}

	if (media == FluxMediaAudio) {
		session_->context.audioDirection = direction;
	}
	if (media == FluxMediaVideo) {
		session_->context.videoDirection = direction;
	}
	return Flux_Ok;
}
