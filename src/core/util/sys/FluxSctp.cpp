//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#include "FluxSctp.h"

#include <internal/util/sys/FluxEndian.h>
#include <internal/util/sys/FluxLog.h>
#include <ssl/FluxRtcDtls.h>

#include <cerrno>
#include <cstdlib>
#include <cstring>

#if Flux_Enable_Datachannel

namespace {

int32_t sctpConnOutputTrampoline(void* addr, void* buf, size_t length, uint8_t /*tos*/, uint8_t /*setDf*/) {
	auto* sctp = static_cast<FluxSctp*>(addr);
	if (sctp != nullptr && sctp->onSendDtlsMsg) {
		sctp->onSendDtlsMsg(static_cast<char*>(buf), static_cast<int32_t>(length));
	}
	return Flux_Ok;
}

int sctpReceiveTrampoline(struct socket* /*sock*/, union sctp_sockstore /*addr*/, void* data,
                          size_t datalen, struct sctp_rcvinfo rcv, int flags, void* ulpInfo) {
	auto* sctp = static_cast<FluxSctp*>(ulpInfo);
	const uint16_t streamId = rcv.rcv_sid;
	const uint32_t ppid = flux_ntohl(rcv.rcv_ppid);
	const uint16_t ssn = rcv.rcv_ssn;

	if (sctp != nullptr && (ppid == FLUX_DATA_CHANNEL_STRING || ppid == FLUX_DATA_CHANNEL_BINARY)) {
		if (sctp->onReceiveMsg) {
			sctp->onReceiveMsg(streamId, ssn, ppid, flags, static_cast<uint8_t*>(data), datalen);
		}
	}

	std::free(data);
	return Flux_Ok;
}

} // namespace

FluxSctp::~FluxSctp() {
	destroy();
}

void FluxSctp::init(SendDtlsCallback onSendDtls, ReceiveMsgCallback onReceive) {
	if (initialized_) {
		destroy();
	}

	onSendDtlsMsg = std::move(onSendDtls);
	onReceiveMsg = std::move(onReceive);
	ordered = 1;
	maxRetransmits = static_cast<uint16_t>(-1);

	usrsctp_init(0, &sctpConnOutputTrampoline, nullptr);
	usrsctp_sysctl_set_sctp_ecn_enable(0);

	struct sockaddr_conn localConn{};
	struct sockaddr_conn remoteConn{};
	localConn.sconn_family = AF_CONN;
	localConn.sconn_port = flux_htons(kFluxSctpDefaultPort);
	localConn.sconn_addr = this;

	remoteConn.sconn_family = AF_CONN;
	remoteConn.sconn_port = flux_htons(kFluxSctpDefaultPort);
	remoteConn.sconn_addr = this;

	usrsctp_register_address(this);
	localSock = usrsctp_socket(AF_CONN, SOCK_STREAM, IPPROTO_SCTP, &sctpReceiveTrampoline, nullptr, 0, this);
	usrsctp_set_ulpinfo(localSock, this);

	int32_t err = usrsctp_set_non_blocking(localSock, 1);
	if (err < 0) {
		fluxrtc::log::error("usrsctp_set_non_blocking() failed: %s", std::strerror(errno));
	}

	struct linger lingerOpt{};
	lingerOpt.l_onoff = 1;
	lingerOpt.l_linger = 0;
	err = usrsctp_setsockopt(localSock, SOL_SOCKET, SO_LINGER, &lingerOpt, sizeof(lingerOpt));
	if (err < 0) {
		fluxrtc::log::error("usrsctp_setsockopt(SO_LINGER) failed: %s", std::strerror(errno));
	}

	struct sctp_assoc_value av{};
	av.assoc_value = SCTP_ENABLE_RESET_STREAM_REQ | SCTP_ENABLE_RESET_ASSOC_REQ | SCTP_ENABLE_CHANGE_ASSOC_REQ;
	err = usrsctp_setsockopt(localSock, IPPROTO_SCTP, SCTP_ENABLE_STREAM_RESET, &av, sizeof(av));
	if (err < 0) {
		fluxrtc::log::error("usrsctp_setsockopt(SCTP_ENABLE_STREAM_RESET) failed: %s", std::strerror(errno));
	}

	uint32_t on = 1;
	err = usrsctp_setsockopt(localSock, IPPROTO_SCTP, SCTP_NODELAY, &on, sizeof(on));
	if (err < 0) {
		fluxrtc::log::error("usrsctp_setsockopt(SCTP_NODELAY) failed: %s", std::strerror(errno));
	}

	const uint16_t eventTypes[] = {
	    SCTP_ADAPTATION_INDICATION,
	    SCTP_ASSOC_CHANGE,
	    SCTP_ASSOC_RESET_EVENT,
	    SCTP_REMOTE_ERROR,
	    SCTP_SHUTDOWN_EVENT,
	    SCTP_SEND_FAILED_EVENT,
	    SCTP_STREAM_RESET_EVENT,
	    SCTP_STREAM_CHANGE_EVENT,
	};
	struct sctp_event event{};
	event.se_assoc_id = SCTP_FUTURE_ASSOC;
	event.se_on = 1;
	for (uint16_t evType : eventTypes) {
		event.se_type = evType;
		err = usrsctp_setsockopt(localSock, IPPROTO_SCTP, SCTP_EVENT, &event, sizeof(event));
		if (err < 0) {
			fluxrtc::log::error("usrsctp_setsockopt(SCTP_EVENT) failed: %s", std::strerror(errno));
		}
	}

	struct sctp_initmsg initmsg{};
	initmsg.sinit_num_ostreams = 300;
	initmsg.sinit_max_instreams = 300;
	err = usrsctp_setsockopt(localSock, IPPROTO_SCTP, SCTP_INITMSG, &initmsg, sizeof(initmsg));
	if (err < 0) {
		fluxrtc::log::error("usrsctp_setsockopt(SCTP_INITMSG) failed: %s", std::strerror(errno));
	}

	err = usrsctp_bind(localSock, reinterpret_cast<struct sockaddr*>(&localConn), sizeof(localConn));
	if (err < 0) {
		fluxrtc::log::error("usrsctp_bind() failed: %s", std::strerror(errno));
	}

	(void)usrsctp_connect(localSock, reinterpret_cast<struct sockaddr*>(&remoteConn), sizeof(remoteConn));

	struct sctp_paddrparams peerAddrParams{};
	std::memcpy(&peerAddrParams.spp_address, &remoteConn, sizeof(remoteConn));
	peerAddrParams.spp_flags = SPP_PMTUD_DISABLE;
	peerAddrParams.spp_pathmtu = kFluxSctpMtu;
	err = usrsctp_setsockopt(localSock, IPPROTO_SCTP, SCTP_PEER_ADDR_PARAMS, &peerAddrParams, sizeof(peerAddrParams));
	if (err < 0) {
		fluxrtc::log::error("usrsctp_setsockopt(SCTP_PEER_ADDR_PARAMS) failed: %s", std::strerror(errno));
	}

	initialized_ = true;
}

void FluxSctp::destroy() noexcept {
	if (!initialized_) {
		return;
	}
	initialized_ = false;
	usrsctp_deregister_address(this);
	if (localSock != nullptr) {
		usrsctp_set_ulpinfo(localSock, nullptr);
		usrsctp_shutdown(localSock, SHUT_RDWR);
		usrsctp_close(localSock);
		localSock = nullptr;
	}
	onSendDtlsMsg = nullptr;
	onReceiveMsg = nullptr;
}

void FluxSctp::sendData(FluxFrame* msgFrame) {
	if (!initialized_ || localSock == nullptr || msgFrame == nullptr) {
		return;
	}

	std::memset(&spa, 0, sizeof(struct sctp_sendv_spa));
	spa.sendv_flags |= SCTP_SEND_SNDINFO_VALID;
	spa.sendv_sndinfo.snd_sid = streamId;
	spa.sendv_sndinfo.snd_flags = SCTP_EOR;

	if (ordered) {
		spa.sendv_prinfo.pr_policy = SCTP_PR_SCTP_NONE;
		spa.sendv_prinfo.pr_value = 0;
	} else {
		spa.sendv_flags |= SCTP_SEND_PRINFO_VALID;
		spa.sendv_sndinfo.snd_flags |= SCTP_UNORDERED;
		if (maxPacketLifeTime != 0) {
			spa.sendv_prinfo.pr_policy = SCTP_PR_SCTP_TTL;
		} else if (maxRetransmits != 0) {
			spa.sendv_prinfo.pr_policy = SCTP_PR_SCTP_RTX;
		}
	}

	fluxrtc::endian::putBe32(reinterpret_cast<char*>(&spa.sendv_sndinfo.snd_ppid),
	                         static_cast<uint32_t>(msgFrame->mediaType));

	const auto err = usrsctp_sendv(localSock, msgFrame->payload, msgFrame->nb, nullptr, 0,
	                               &spa, sizeof(spa), SCTP_SENDV_SPA, 0);
	if (err < 0) {
		fluxrtc::log::error("sctp send error(%lld)", static_cast<long long>(err));
	}
}

void FluxSctp::receiveData(char* data, int32_t nb) {
	if (initialized_ && data != nullptr && nb > 0) {
		usrsctp_conninput(this, data, nb, 0);
	}
}

#endif
