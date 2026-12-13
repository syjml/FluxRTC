//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//

#include <rtc/FluxRtcConnection.h>

#include <internal/rtc/FluxPeerConnection.h>
#include <internal/util/sys/FluxLog.h>
#include <internal/video/FluxMeta.h>

namespace {

FluxRtcConnection* peerConn(FluxPeer* peer) noexcept {
	return (peer && peer->conn) ? static_cast<FluxRtcConnection*>(peer->conn) : nullptr;
}

const FluxRtcConnection* peerConn(const FluxPeer* peer) noexcept {
	return (peer && peer->conn) ? static_cast<const FluxRtcConnection*>(peer->conn) : nullptr;
}

} // namespace

FluxPeerConnection::~FluxPeerConnection() {
	close();
}

void FluxPeerConnection::initPeer(FluxPeer* p) {
	if (p == nullptr) {
		return;
	}
	if (p->conn == nullptr) {
		p->conn = new FluxRtcConnection(&p->peerInfo, &p->peerCallback);
	}
}

void FluxPeerConnection::init() {
	initPeer(&peer);
}

int32_t FluxPeerConnection::close() {
	auto* conn = peerConn(&peer);
	if (!conn) {
		return ERROR_RTC_PEERCONNECTION;
	}

	const auto state = conn->connectionState();
	if (state == Flux_Conn_State_Disconnected || state == Flux_Conn_State_Closed) {
		delete conn;
		peer.conn = nullptr;
		return Flux_Ok;
	}

	conn->setConnectionState(Flux_Conn_State_Disconnected);
	conn->onConnectionStateChange(Flux_Conn_State_Disconnected);
	fluxrtc::log::trace("\nwebrtc disconnected\n");
	conn->close();
	delete conn;
	peer.conn = nullptr;
	return Flux_Ok;
}

int32_t FluxPeerConnection::addAudioTrack(FluxAudioCodec codec) {
	auto* conn = peerConn(&peer);
	return conn ? conn->addAudioTrack(codec) : ERROR_RTC_PEERCONNECTION;
}

int32_t FluxPeerConnection::addVideoTrack(FluxVideoCodec codec) {
	auto* conn = peerConn(&peer);
	return conn ? conn->addVideoTrack(codec) : ERROR_RTC_PEERCONNECTION;
}

int32_t FluxPeerConnection::addTransceiver(FluxMediaTrack media, FluxRtcDirection direction) {
	auto* conn = peerConn(&peer);
	return conn ? conn->addTransceiver(media, direction) : ERROR_RTC_PEERCONNECTION;
}

int32_t FluxPeerConnection::createOffer(FluxPeer* p, char** psdp) {
	auto* conn = peerConn(p);
	return conn ? conn->createOffer(psdp) : ERROR_RTC_PEERCONNECTION;
}

int32_t FluxPeerConnection::createOffer(char** psdp) {
	return createOffer(&peer, psdp);
}

int32_t FluxPeerConnection::createAnswer(char* answer) {
	auto* conn = peerConn(&peer);
	return conn ? conn->createAnswer(answer) : ERROR_RTC_PEERCONNECTION;
}

int32_t FluxPeerConnection::createDataChannel() {
	auto* conn = peerConn(&peer);
	return conn ? conn->createDataChannel() : ERROR_RTC_PEERCONNECTION;
}

int32_t FluxPeerConnection::setLocalDescription(FluxPeer* p, char* sdp) {
	auto* conn = peerConn(p);
	return conn ? conn->setLocalDescription(sdp) : ERROR_RTC_PEERCONNECTION;
}

int32_t FluxPeerConnection::setLocalDescription(char* sdp) {
	return setLocalDescription(&peer, sdp);
}

int32_t FluxPeerConnection::setRemoteDescription(FluxPeer* p, char* sdp) {
	auto* conn = peerConn(p);
	return conn ? conn->setRemoteDescription(sdp) : ERROR_RTC_PEERCONNECTION;
}

int32_t FluxPeerConnection::setRemoteDescription(char* sdp) {
	return setRemoteDescription(&peer, sdp);
}

fluxbool FluxPeerConnection::isAlive() const {
	const auto* conn = peerConn(&peer);
	return conn ? conn->isAlive() : fluxfalse;
}

fluxbool FluxPeerConnection::isConnected(const FluxPeer* p) {
	const auto* conn = peerConn(p);
	return conn ? conn->isConnected() : fluxfalse;
}

fluxbool FluxPeerConnection::isConnected() const {
	return isConnected(&peer);
}

int32_t FluxPeerConnection::onAudio(const std::shared_ptr<const fluxrtc::detail::PacketBatch>& audioBatch) {
	auto* conn = peerConn(&peer);
	if (!conn || !audioBatch) {
		return ERROR_RTC_PEERCONNECTION;
	}
	return conn->onAudio(audioBatch);
}

int32_t FluxPeerConnection::onVideo(const std::shared_ptr<const fluxrtc::detail::PacketBatch>& videoBatch) {
	auto* conn = peerConn(&peer);
	if (!conn || !videoBatch) {
		return ERROR_RTC_PEERCONNECTION;
	}
	return conn->onVideo(videoBatch);
}

int32_t FluxPeerConnection::onMessage(FluxFrame* msgFrame) {
	auto* conn = peerConn(&peer);
	if (!conn || msgFrame == nullptr) {
		return ERROR_RTC_PEERCONNECTION;
	}
	return conn->onMessage(msgFrame);
}

int32_t FluxPeerConnection::addIceCandidate(char* candidateStr) {
	auto* conn = peerConn(&peer);
	if (!conn || candidateStr == nullptr) {
		return ERROR_RTC_PEERCONNECTION;
	}
	return conn->addIceCandidate(candidateStr);
}

int32_t FluxPeerConnection::sendRtcMessage(FluxRtcMessageType mess) {
	auto* conn = peerConn(&peer);
	return conn ? conn->notify(mess) : ERROR_RTC_PEERCONNECTION;
}

int32_t FluxPeerConnection::sendRequestPli() {
	auto* conn = peerConn(&peer);
	return conn ? conn->sendRequestPli() : ERROR_RTC_PEERCONNECTION;
}

FluxIceCandidateType FluxPeerConnection::iceCandidateType() const {
	const auto* conn = peerConn(&peer);
	return conn ? conn->iceCandidateType() : FluxIceHost;
}

FluxRtcConnectionState FluxPeerConnection::connectionState() const {
	const auto* conn = peerConn(&peer);
	return conn ? conn->connectionState() : Flux_Conn_State_New;
}
