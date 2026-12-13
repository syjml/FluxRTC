//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#include <ice/FluxTurnConnection.h>

#include <internal/util/sys/FluxLog.h>
#include <internal/util/sys/FluxSocket.h>
#include <internal/util/sys/FluxEndian.h>
#include <internal/util/sys/FluxString.h>
#include <rtc/FluxRtcSession.h>

#include <internal/ssl/FluxSsl.h>


int32_t flux_turnconn_receive(FluxTurnSession *session, char *data, int32_t nb);

void flux_turn_addFingerprint(FluxTurnSession *session, fluxrtc::ByteBuffer *stream,
		fluxbool addFingerprint) {
	uint32_t ret = 0;
	char keystr[256] = { 0 };
	char key[128] = { 0 };
	if(session==NULL||stream==NULL)
		return;

	stream->data()[2] = ((stream->pos() - 20 + 24) & 0x0000FF00) >> 8;
	stream->data()[3] = ((stream->pos() - 20 + 24) & 0x000000FF);


	std::snprintf(keystr, sizeof(keystr), "%s:%s:%s", session->server->username,
			session->realm, session->server->password);

	fluxrtc::ssl::md5(reinterpret_cast<const uint8_t*>(keystr), std::strlen(keystr), reinterpret_cast<uint8_t*>(key));
	//MessageIntegrity
	char *hmac = NULL;
	ret = session->stun.encodeHmac(stream, key, &hmac);
	stream->writeBytes(hmac, ret);
	std::free(hmac);
	hmac = nullptr;

	if (addFingerprint) {
		stream->data()[2] = ((stream->pos() - 20 + 8) & 0x0000FF00)
						>> 8;
		stream->data()[3] = ((stream->pos() - 20 + 8) & 0x000000FF);

		char *fingerprint = NULL;
		ret = session->stun.encodeFingerprint(stream, &fingerprint);
		stream->writeBytes(fingerprint, ret);
		std::free(fingerprint);
		fingerprint = nullptr;
	}
}

int32_t flux_turn_encode_allocate(FluxTurnSession *session, uint8_t protocol,
		fluxbool beforCredential) {
	uint32_t ret = 0;
	char *transportStr = NULL;
	char s[1024] = { 0 };
	fluxrtc::ByteBuffer stream;
	FluxStunPacket packet;
	if(session==NULL)
		return ERROR_RTC_TURN;

	stream.reset(s, 1024);

	std::memset(&packet, 0, sizeof(FluxStunPacket));
	packet.message_type = StunAllocate;

	std::memset(&session->response, 0, sizeof(FluxTurnResponseData));

	session->stun.encodeHeader(&packet, &stream, 0);

	ret = session->stun.encodeTransport(protocol, &transportStr);
	stream.writeBytes(transportStr, ret);
	std::free(transportStr);
	transportStr = nullptr;

	if (!beforCredential) {
#if 0
		int32_t lifetime=session->lifetime;
		char* lifetimeStr=NULL;
		ret=session->stun.encodeLifetime(lifetime,&lifetimeStr);
		stream.writeBytes(lifetimeStr, ret);
		std::free(lifetimeStr);
		lifetimeStr = nullptr;
#endif
		char *username = NULL;
		ret = session->stun.encodeUsername(session->server->username,&username);

		stream.writeBytes(username, ret);
		std::free(username);
		username = nullptr;

		char *realm = NULL;
		ret = session->stun.encodeRealm(session->realm, &realm);
		stream.writeBytes(realm, ret);
		std::free(realm);
		realm = nullptr;

		char *nonce = NULL;
		ret = session->stun.encodeNonce((char*) session->nonce,
				session->nonceLen, &nonce);
		stream.writeBytes(nonce, ret);
		std::free(nonce);
		nonce = nullptr;

		flux_turn_addFingerprint(session, &stream, fluxfalse);
	}

	stream.data()[2] = ((stream.pos() - 20) & 0x0000FF00) >> 8;
	stream.data()[3] = ((stream.pos() - 20) & 0x000000FF);

	return session->sock->write(s,
			stream.pos());
}

int32_t flux_turn_encode_refresh(FluxTurnSession *session, fluxbool isClose) {
	uint32_t ret = 0;
	char s[1024] = { 0 };
	FluxStunPacket packet;
	fluxrtc::ByteBuffer stream;
	if(session==NULL) return ERROR_RTC_TURN;

	stream.reset(s, 1024);

	std::memset(&packet, 0, sizeof(FluxStunPacket));
	packet.message_type = StunRefresh;

	std::memset(&session->response, 0, sizeof(FluxTurnResponseData));

	session->stun.encodeHeader(&packet, &stream, 0);

	if (isClose) {
		int32_t lifetime = 0;
		char *lifetimeStr = NULL;
		ret = session->stun.encodeLifetime(lifetime, &lifetimeStr);
		stream.writeBytes(lifetimeStr, ret);
		std::free(lifetimeStr);
		lifetimeStr = nullptr;
	}

	char *username = NULL;
	ret = session->stun.encodeUsername(session->server->username, &username);
	stream.writeBytes(username, ret);
	std::free(username);
	username = nullptr;

	char *realm = NULL;
	ret = session->stun.encodeRealm(session->realm, &realm);
	stream.writeBytes(realm, ret);
	std::free(realm);
	realm = nullptr;

	char *nonce = NULL;
	ret = session->stun.encodeNonce((char*) session->nonce, session->nonceLen,
			&nonce);
	stream.writeBytes(nonce, ret);
	std::free(nonce);
	nonce = nullptr;

	flux_turn_addFingerprint(session, &stream, fluxfalse);

	stream.data()[2] = ((stream.pos() - 20) & 0x0000FF00) >> 8;
	stream.data()[3] = ((stream.pos() - 20) & 0x000000FF);

	return session->sock->write(s,
			stream.pos());
}

int32_t flux_turn_encode_permission(FluxTurnSession *session,
		FluxTurnPeer *peer) {
	uint32_t ret = 0;
	char s[1024] = { 0 };
	fluxrtc::ByteBuffer stream;
	FluxStunPacket packet;
	if(session==NULL || peer==NULL)
		return ERROR_RTC_TURN;

	stream.reset(s, 1024);

	std::memset(&packet, 0, sizeof(FluxStunPacket));
	packet.message_type = StunPermission;

	std::memset(&session->response, 0, sizeof(FluxTurnResponseData));

	session->stun.encodeHeader(&packet, &stream, 0);

	char *hostStr = NULL;
	ret = session->stun.encodePeerAddressIpv4(&peer->address,&hostStr);
	stream.writeBytes(hostStr, ret);
	std::free(hostStr);
	hostStr = nullptr;

	char *username = NULL;
	ret = session->stun.encodeUsername(session->server->username, &username);
	stream.writeBytes(username, ret);
	std::free(username);
	username = nullptr;

	char *realm = NULL;
	ret = session->stun.encodeRealm(session->realm, &realm);
	stream.writeBytes(realm, ret);
	std::free(realm);
	realm = nullptr;

	char *nonce = NULL;
	ret = session->stun.encodeNonce((char*) session->nonce, session->nonceLen,
			&nonce);
	stream.writeBytes(nonce, ret);
	std::free(nonce);
	nonce = nullptr;

	flux_turn_addFingerprint(session, &stream, fluxfalse);

	stream.data()[2] = ((stream.pos() - 20) & 0x0000FF00) >> 8;
	stream.data()[3] = ((stream.pos() - 20) & 0x000000FF);
	return session->sock->write(s,
			stream.pos());
}

int32_t flux_turn_encode_bindChannel(FluxTurnSession *session,
		FluxTurnPeer *peer) {
	uint32_t ret = 0;
	char s[1024] = { 0 };
	fluxrtc::ByteBuffer stream;
	FluxStunPacket packet;
	if(session==NULL || peer==NULL)
		return ERROR_RTC_TURN;

	stream.reset(s, 1024);

	std::memset(&packet, 0, sizeof(FluxStunPacket));
	packet.message_type = StunChannelBindingRequest;

	session->stun.encodeHeader(&packet, &stream, 0);

	std::memset(&session->response, 0, sizeof(FluxTurnResponseData));

	uint16_t channelNum = peer->channelNumber;

	char *chnnelNumStr = NULL;
	ret = session->stun.encodeChannelNumber(channelNum, &chnnelNumStr);
	stream.writeBytes(chnnelNumStr, ret);
	std::free(chnnelNumStr);
	chnnelNumStr = nullptr;

	char *hostStr = NULL;
	ret = session->stun.encodePeerAddressIpv4(&peer->address, &hostStr);
	stream.writeBytes(hostStr, ret);
	std::free(hostStr);
	hostStr = nullptr;

	char *username = NULL;
	ret = session->stun.encodeUsername(session->server->username, &username);
	stream.writeBytes(username, ret);
	std::free(username);
	username = nullptr;

	char *realm = NULL;
	ret = session->stun.encodeRealm(session->realm, &realm);
	stream.writeBytes(realm, ret);
	std::free(realm);
	realm = nullptr;

	char *nonce = NULL;
	ret = session->stun.encodeNonce((char*) session->nonce, session->nonceLen,
			&nonce);
	stream.writeBytes(nonce, ret);
	std::free(nonce);
	nonce = nullptr;

	flux_turn_addFingerprint(session, &stream, fluxfalse);

	stream.data()[2] = ((stream.pos() - 20) & 0x0000FF00) >> 8;
	stream.data()[3] = ((stream.pos() - 20) & 0x000000FF);
	return session->sock->write(s,
			stream.pos());
}

int32_t flux_turn_encode_sendIndication(FluxTurnSession *session,
		FluxTurnPeer *peer, char *data) {
	uint32_t ret = 0;
	char s[1024] = { 0 };
	fluxrtc::ByteBuffer stream;
	FluxStunPacket packet;
	if(session==NULL||peer==NULL)
		return ERROR_RTC_TURN;

	stream.reset(s, 1024);

	std::memset(&packet, 0, sizeof(FluxStunPacket));
	packet.message_type = StunSendIndication;

	std::memset(&session->response, 0, sizeof(FluxTurnResponseData));

	session->stun.encodeHeader(&packet, &stream, 0);

	char *hostStr = NULL;
	ret = session->stun.encodePeerAddressIpv4(&peer->address, &hostStr);
	stream.writeBytes(hostStr, ret);
	std::free(hostStr);
	hostStr = nullptr;

	char *tdata = NULL;
	ret = session->stun.encodeData(data, &tdata);
	stream.writeBytes(tdata, ret);
	std::free(tdata);
	tdata = nullptr;

	stream.data()[2] = ((stream.pos() - 20) & 0x0000FF00) >> 8;
	stream.data()[3] = ((stream.pos() - 20) & 0x000000FF);

	return session->sock->write(s,
			stream.pos());
}

static int32_t flux_turn_encode_request(FluxTurnSession *session) {
	char tmp[1024] = { 0 };
	fluxrtc::ByteBuffer stream;
	if(session==NULL)
		return ERROR_RTC_TURN;

	stream.reset(tmp, 1024);

	session->stun.encodeRequest(&stream, session->server->username, session->server->password);
	return session->sock->write(stream.data(),
			stream.pos());

}

static int32_t flux_turn_decode(FluxTurnSession *session, char *buf,
		const int32_t nb_buf) {
	uint16_t message_len;
	int32_t err = Flux_Ok;
	fluxrtc::ByteBuffer stream;
	char magic_cookie[4];
	char transcation_id[13]={0};

	if(session==NULL||buf==NULL)
		return ERROR_RTC_TURN;

	stream.reset(buf, nb_buf);

	if (stream.left() < 20) {
		return fluxrtc::log::errorCode(ERROR_RTC_STUN,
				"ERROR_RTC_STUN invalid stun packet, size=%d", stream.capacity());
	}

	stream.skip(2);
	message_len = stream.readBe16();

	stream.readBytes(magic_cookie, 4);

	stream.readBytes(transcation_id, 12);
	//stream.skip(12);
	if (nb_buf != 20 + message_len) {
		return fluxrtc::log::errorCode(ERROR_RTC_STUN,
				"ERROR_RTC_STUN invalid stun packet, message_len=%d, nb_buf=%d",
				message_len, nb_buf);
	}

	while (stream.left() >= 4) {
		uint16_t type = stream.readBe16();
		uint16_t len = stream.readBe16();

		if (stream.left() < len) {
			return fluxrtc::log::errorCode(ERROR_RTC_STUN, "invalid stun packet");
		}

		char *val = (char*) std::calloc(len + 1, 1);
		stream.readBytes(val, len);
		// padding
		if (len % 4 != 0) {
			stream.skip(4 - (len % 4));
		}

		switch (type) {
		case StunErrorCode: {
			uint8_t stunClass = *(val + 2);
			uint8_t stunCode = *(val + 3);
			session->response.errorCode = 100 * stunClass + stunCode;
			break;
		}
		case StunXorRelayedAddress: {
			if(*(val+1)==1){
				const uint16_t portHost = fluxrtc::endian::getBe16((uint8_t*)val+2) ^ ((uint16_t)(kStunMagicCookie >> 16));
				const uint32_t ipHost = fluxrtc::endian::getBe32((uint8_t*)val+4) ^ kStunMagicCookie;
				session->response.address.setIPv4Network(flux_ntohl(ipHost), flux_ntohs(portHost));
			}
			break;
		}
		case StunLifetime: {
			session->response.lifetime = fluxrtc::endian::getBe32((uint8_t*) val);
			break;
		}
		case StunRealm: {
			if (std::strlen(session->realm))		break;
			std::memset(session->realm, 0, sizeof(session->realm));
			std::memcpy(session->realm, val, len);
			break;
		}
		case StunNonce: {
			std::memset(session->response.nonce, 0, sizeof(session->response.nonce));
			session->response.nonceLen = len;
			std::memcpy(session->response.nonce, val, len);
			break;
		}
		case StunData: {
			fluxrtc::log::trace("recv turn data size=%d,", len);
			break;
		}
		default: {
			break;
		}
		}
		std::free(val);
		val = nullptr;
	}

	return err;
}

int32_t flux_rtc_turn_sendData(FluxRtcSocketSession *session, char *data, int32_t nb) {
	int32_t nbytes=0;
	if (session == NULL || !session->isStart || session->notRemoteInit
			|| data == NULL)
		return ERROR_RTC_SOCKET;

	std::memcpy(session->buffer + 4, data, nb);
	fluxrtc::endian::putBe16(session->buffer + 2, nb);
	{
		std::lock_guard<std::mutex> lock(session->sendMutex);
		if(session->socketProtocol==Flux_Socket_Protocol_Udp)
			nbytes=fluxrtc::net::sendTo(session->fd, session->buffer, nb + 4, session->remote_addr, 0);
		else
			nbytes=fluxrtc::net::send(session->fd, session->buffer, nb + 4);
	}


	return  nbytes> 0 ? Flux_Ok : ERROR_RTC_TURN;
}

static int32_t flux_turnconn_sendData(FluxTurnSession *psession, int32_t uid,
		char *data, int32_t nb) {
	int32_t i;
	int32_t nbytes=0;
	int32_t blank=4-nb%4;
	FluxTurnPeer *peer;
	FluxRtcSocketSession *session = &psession->sock->session;

	if (psession == NULL || data == NULL)
		return ERROR_RTC_TURN;

	if (session == NULL || !session->isStart || session->notRemoteInit
			|| psession->state != FluxTurnReady){
		return ERROR_RTC_SOCKET;
	}

	if(blank==4)
		blank=0;
	else
		std::memset(session->buffer + 4 + nb,0,blank);

	std::memcpy(session->buffer + 4, data, nb);
	fluxrtc::endian::putBe16(session->buffer + 2, nb);

	for (i = 0; i < psession->peers.size(); i++) {
		peer = psession->peers[i];
		if (peer && peer->state == FluxTurnReady && peer->uid == uid) {
			{
				std::lock_guard<std::mutex> lock(session->sendMutex);
				fluxrtc::endian::putBe16(session->buffer, peer->channelNumber);

				if(session->socketProtocol==Flux_Socket_Protocol_Udp)
					nbytes=fluxrtc::net::sendTo(session->fd, session->buffer, nb + 4+blank, session->remote_addr, 0);
				else
					nbytes=fluxrtc::net::send(session->fd, session->buffer, nb + 4+blank);
			}

			return  nbytes> 0 ? Flux_Ok : ERROR_RTC_TURN;
		}
	}

	return ERROR_RTC_TURN;
}




static void flux_turnconn_updateNonce(FluxTurnSession *session) {
	if(session==NULL)
		return ;

	if (session->response.nonceLen > 0) {

		std::memset(session->nonce, 0, sizeof(session->nonce));
		session->nonceLen = session->response.nonceLen;
		std::memcpy(session->nonce, session->response.nonce,
				session->response.nonceLen);
	}
}

static int32_t flux_turnconn_handleError(FluxTurnSession *session, char *data,
		int32_t nb) {
	uint16_t stuntype;

	if(session==NULL || data==NULL)
		return ERROR_RTC_TURN;
	stuntype = fluxrtc::endian::getBe16((uint8_t*) data);

	switch (stuntype) {
	case StunAllocateErrorResponse:{
		if (session->state == FluxTurnAllocate){
			fluxrtc::log::error("StunAllocateErrorResponse");
			session->errorCode=FluxTurnAllocateError;
			break;
		}
		if (session->state < FluxTurnAllocate)
			session->state = FluxTurnAllocate;
		break;
	}
	case StunRefreshErrorResponse:
		fluxrtc::log::error("StunRefreshErrorResponse");
		session->errorCode = FluxTurnRefreshError;
		break;
	case StunPermissionErrorResponse:
		fluxrtc::log::error("StunPermissionErrorResponse");
		session->errorCode = FluxTurnPermissionError;
		break;
	case StunChannelBindErrorResponse:
		fluxrtc::log::error("StunChannelBindErrorResponse");
		session->errorCode = FluxTurnBindChannelError;
		break;
	default:
		fluxrtc::log::error("FluxTurnKwnownError");
		session->errorCode = FluxTurnKwnownError;
		break;
	}

	switch (session->response.errorCode) {
	case Flux_Turn_Error_BadRequest:
		fluxrtc::log::warn("Flux_Turn_Error_Bad_Request");
		break;
	case Flux_Turn_Error_Unauthoorized:
		flux_turnconn_updateNonce(session);
		fluxrtc::log::warn("Flux_Turn_Error_Unauthoorized");
		break;
	case Flux_Turn_Error_Nonce:
		flux_turnconn_updateNonce(session);
		fluxrtc::log::warn("Flux_Turn_Error_Nonce");
		break;
	}

	return Flux_Ok;
}

static int32_t flux_turnconn_handleRecv(FluxTurnSession *session, char *data,
		int32_t nb) {
	uint16_t stuntype;
	int32_t i;
	int32_t err = Flux_Ok;
	char* ip=NULL;

	if(session==NULL || data==NULL)
		return ERROR_RTC_TURN;

	stuntype = fluxrtc::endian::getBe16((uint8_t*) data);

	switch (stuntype) {
	case StunDataIndication:
		break;
	case StunBindingSuccessResponse:
		if (session->state == FluxTurnNew)
			session->state = FluxTurnCredential;
		break;
	case StunAllocateSuccessResponse:
		if (session->state == FluxTurnCredential) {
			session->state = FluxTurnAllocate;
			break;
		}
		(session->server->turnAddress) = (session->response.address);
		(session->relayAddress) = (session->response.address);
		ip=(char*)std::calloc(64,1);
		(session->relayAddress).writeIpString(ip, 64);
		fluxrtc::log::trace("\nturn allocate ip=%s,turn port=%hu,lifetime=%d",ip, (session->relayAddress).port(),
				session->response.lifetime);
		if (session->response.lifetime > 0)
			session->lifetime = session->response.lifetime;
		session->allocateOuttime = fluxrtc::time::uptimeMicros() / FLUX_UTIME_SECONDS
				+ session->lifetime;
		session->state = FluxTurnPermission;
		break;
	case StunRefreshteSuccessResponse:
		session->allocateOuttime = fluxrtc::time::uptimeMicros() / FLUX_UTIME_SECONDS
		+ session->lifetime;
		break;
	case StunPermissionSuccessResponse:
		for (auto* peer : session->peers) {
			if (peer->state == FluxTurnPermission) {
				peer->state = FluxTurnBindChannel;
				peer->lifetimeOuttime =
						fluxrtc::time::uptimeMicros() / FLUX_UTIME_SECONDS
						+ Flux_Turn_Permission_Lifetime;
			}
		}
		session->permissionCount++;
		if (session->state < FluxTurnBindChannel)
			session->state = FluxTurnBindChannel;
		break;
	case StunChannelBindSuccessResponse:
		for (auto* peer : session->peers) {
			if (peer->state == FluxTurnBindChannel) {
				peer->state = FluxTurnReady;
				peer->lifetimeOuttime =
						fluxrtc::time::uptimeMicros() / FLUX_UTIME_SECONDS
						+ Flux_Turn_Permission_Lifetime;
			}
		}
		if (session->state < FluxTurnReady)
			session->state = FluxTurnReady;
		session->waitTime = 1000;
		break;
	default:
		break;
	}
	return err;
}

int32_t flux_turnconn_receive(FluxTurnSession *session, char *data, int32_t nb) {
	uint16_t channelNum = 0;
	uint16_t stuntype = 0;
	int32_t i;
	int32_t err = Flux_Ok;

	int32_t len = 0;

	if(session==NULL)
		return ERROR_RTC_TURN;


	if (fluxrtc::endian::getBe32((uint8_t*) data + 4) == kStunMagicCookie) { //turn
		std::memset(&session->response, 0, sizeof(FluxTurnResponseData));

		flux_turn_decode(session, data, nb);
		stuntype = fluxrtc::endian::getBe16((uint8_t*) data);

		if ((stuntype >= StunBindingErrorResponse
				&& stuntype <= StunRefreshErrorResponse)
				|| (stuntype == StunPermissionErrorResponse
						|| stuntype == StunChannelBindErrorResponse)) {
			return flux_turnconn_handleError(session, data, nb);
		} else {
			return flux_turnconn_handleRecv(session, data, nb);
		}
	} else { //channel data

		channelNum = fluxrtc::endian::getBe16((uint8_t*) data);
		len = (int32_t) fluxrtc::endian::getBe16((uint8_t*) data + 2);

		FluxTurnPeer *peer;
		FluxIceSession* iceSession=(FluxIceSession*)session->iceSession;
		for (i = 0; i < session->peers.size(); i++) {
			peer = session->peers[i];
			if (peer && peer->state == FluxTurnReady
					&& peer->channelNumber == channelNum) {
				iceSession->turnUid=peer->uid;
				if (peer->receive) {
					peer->receive(data + 4, len);
				}
				return Flux_Ok;
			}
		}

	}

	return err;
}

static void flux_turnconn_refreshAllocate(FluxTurnSession *session) {
	int32_t i;
	FluxTurnPeer *peer = NULL;

	if(session==NULL)
		return;

	for (i = 0; i < session->peers.size(); i++) {
		peer = session->peers[i];
		if (fluxrtc::time::uptimeMicros() / FLUX_UTIME_SECONDS
				> peer->lifetimeOuttime - 60) {
			peer->state =
					session->permissionCount >= 2 ?
							FluxTurnBindChannel : FluxTurnPermission; //;
			session->waitTime = session->turnReqInterval;
			return;
		}
	}

	if (session->allocateOuttime
			&& fluxrtc::time::uptimeMicros() / FLUX_UTIME_SECONDS
			>= session->allocateOuttime - 60) {

		flux_turn_encode_refresh(session, fluxfalse);
		return;
	}

}

static int32_t flux_run_turnconn_app(FluxTurnSession *session) {
	int32_t i;
	int32_t err = Flux_Ok;
	if(session==NULL)
		return ERROR_RTC_TURN;

	session->isLoop = fluxtrue;

	while (session->isLoop) {
		fluxrtc::thread::sleepMillis(static_cast<uint64_t>(session->waitTime));
		switch (session->state) {
		case FluxTurnNew:
			err = flux_turn_encode_request(session);
			break;
		case FluxTurnCredential:
			err = flux_turn_encode_allocate(session, Flux_Turn_Transport_Udp,
					fluxtrue);
			break;
		case FluxTurnAllocate:
			if(session->nonceLen==0) break;
			err = flux_turn_encode_allocate(session, Flux_Turn_Transport_Udp,
					fluxfalse);
			break;
		case FluxTurnPermission:
			if (session->peers.empty())
				break;
			for (auto* peer : session->peers) {
				if (peer->state == FluxTurnPermission) {
					flux_turn_encode_permission(session, peer);
				}
			}
			break;
		case FluxTurnBindChannel:
			if (session->peers.empty())
				break;
			for (auto* peer : session->peers) {
				if (peer->state == FluxTurnBindChannel) {
					flux_turn_encode_bindChannel(session, peer);
				}
			}
			break;
		case FluxTurnReady:
			flux_turnconn_refreshAllocate(session);
			for (auto* peer : session->peers) {
				switch (peer->state) {
				case FluxTurnPermission:
					flux_turn_encode_permission(session, peer);
					break;

				case FluxTurnBindChannel:
					flux_turn_encode_bindChannel(session, peer);
					break;

				default:
					break;
				}
			}
			break;
		case FluxTurnClose:
			session->lifetime = 0;
			err = flux_turn_encode_refresh(session, fluxtrue);
			break;
		default:
			break;
		}
	}

	return err;
}

void* flux_run_turnconn_handle_thread(void *obj) {
	FluxTurnSession *session = (FluxTurnSession*) obj;
	session->isStart = fluxtrue;
	flux_run_turnconn_app(session);
	session->isStart = fluxfalse;
	return NULL;
}

static int32_t flux_turnconn_start(FluxTurnSession *session) {
	int32_t err = Flux_Ok;
	if(session==NULL)
		return ERROR_RTC_TURN;
	if (session->isStart)
		return Flux_Ok;


	if (session->sock->session.buffer == NULL)
		session->sock->session.buffer = (char*) std::calloc(1500, 1);

	if(session->sock->session.socketProtocol==Flux_Socket_Protocol_Tcp)
		session->sock->session.headerLen=8;

	session->sock->start();

	if (session->workerThread.joinable()) {
		session->workerThread.join();
	}
	try {
		session->workerThread = std::thread([session]() {
			flux_run_turnconn_handle_thread(session);
		});
	} catch (...) {
		fluxrtc::log::error("FluxThread::start could not start thread");
		return ERROR_THREAD;
	}
	return err;
}

static void flux_turnconn_stop(FluxTurnSession *session) {
	if (session == NULL)
		return;
	session->isLoop = fluxfalse;
	session->waitTime = 1;
	session->lifetime = 0;
	flux_turn_encode_refresh(session, fluxtrue);
	session->state = FluxTurnClose;
	if (session->workerThread.joinable()) {
		session->workerThread.join();
	}
}

static int32_t flux_turnconn_addPeer(FluxTurnSession *session, int32_t uid,
		FluxTurnReceiveCallback receive, fluxrtc::net::IpAddress* addr) {
	for (auto* existing : session->peers) {
		if (existing && (addr)->equalsEndpoint(existing->address))
			return Flux_Ok;
	}
	auto* peer = new FluxTurnPeer();
	peer->address = *addr;
	peer->receive = std::move(receive);
	peer->uid = uid;

	if (session->channelNum > Flux_Turn_ChannelNumBase + 31)
		session->channelNum = Flux_Turn_ChannelNumBase;
	peer->channelNumber = session->channelNum;
	session->channelNum++;
	peer->state = FluxTurnPermission;


	{
		std::lock_guard<std::mutex> lock(session->turnMutex);
		session->peers.push(peer);
	}

	session->waitTime = 50;

	return Flux_Ok;
}

int32_t flux_turnconn_removePeer(FluxTurnSession *session, int32_t uid) {
	int32_t i;
	FluxTurnPeer *peer;

	std::lock_guard<std::mutex> lock(session->turnMutex);

	for (i = 0; i < session->peers.size(); i++) {
		peer = session->peers[i];
		if (peer->uid == uid) {
			session->channelNum = peer->channelNumber;
			delete session->peers[i];
			session->peers[i] = nullptr;
			session->peers.removeAt(i);
			return Flux_Ok;
		}
	}
	return Flux_Ok;
}

FluxTurnConnection::FluxTurnConnection(void* piceSession, FluxRtcSocket* sock, int32_t /*localport*/) {
	if (piceSession == nullptr || sock == nullptr) {
		return;
	}

	auto* iceSession = static_cast<FluxIceSession*>(piceSession);
	auto* rtcSession = static_cast<FluxRtcSession*>(iceSession->rtcSession);
	char serverIp[64]{};

	session.iceSession = piceSession;
	session.sock = sock;
	session.server = &iceSession->server;

	sock->session.receive = [this](char* data, int32_t size) {
		flux_turnconn_receive(&session, data, size);
	};

	session.peers.reserve(5);

	fluxrtc::net::resolveHost(session.server->familyType, session.server->serverIp, serverIp, sizeof(serverIp));
	session.sock->updateRemoteAddress(serverIp, session.server->serverPort);

	session.icePwd = static_cast<char*>(std::calloc(33, 1));
	fluxrtc::str::fillRandomAlphaNum(session.icePwd, 32);

	session.isLoop = fluxfalse;
	session.isStart = fluxfalse;
	session.nonceLen = 0;
	session.allocateOuttime = 0;
	session.permissionCount = 0;
	session.channelNum = Flux_Turn_ChannelNumBase;
	session.lifetime = Flux_Turn_Default_Lifetime;
	session.state = FluxTurnNew;

	session.turnReqInterval = rtcSession->context.peerInfo->rtc.turnReqInterval;
	session.waitTime = session.turnReqInterval;
}

FluxTurnConnection::~FluxTurnConnection() {
	stop();

	if (session.sock) {
		session.sock->stop();
		delete session.sock;
		session.sock = nullptr;
	}

	for (auto* p : session.peers) {
		delete p;
	}
	session.peers.clear();

	std::free(session.icePwd);
	session.icePwd = nullptr;
}

fluxbool FluxTurnConnection::isReady() const {
	return session.state == FluxTurnReady ? fluxtrue : fluxfalse;
}

fluxbool FluxTurnConnection::isAllReady() const {
	if (session.peers.empty()) {
		return fluxfalse;
	}
	for (auto* p : session.peers) {
		if (p->state != FluxTurnReady) {
			return fluxfalse;
		}
	}
	return fluxtrue;
}

fluxbool FluxTurnConnection::isAllocated() const {
	return session.state == FluxTurnPermission ? fluxtrue : fluxfalse;
}

int32_t FluxTurnConnection::sendData(int32_t uid, char* data, int32_t nb) {
	return flux_turnconn_sendData(&session, uid, data, nb);
}

int32_t FluxTurnConnection::addPeer(int32_t uid, FluxTurnReceiveCallback receive,
                                    fluxrtc::net::IpAddress* addr) {
	return flux_turnconn_addPeer(&session, uid, std::move(receive), addr);
}

int32_t FluxTurnConnection::removePeer(int32_t uid) {
	return flux_turnconn_removePeer(&session, uid);
}

int32_t FluxTurnConnection::start() {
	return flux_turnconn_start(&session);
}

void FluxTurnConnection::stop() {
	flux_turnconn_stop(&session);
}

