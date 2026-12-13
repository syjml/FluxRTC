//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//

#include <ice/FluxRtcStun.h>
#include <ice/FluxRtcSocket.h>

#include <rtc/FluxRtcRtcp.h>
#include <rtc/FluxRtcSession.h>

#include <internal/util/fluxrtptype.h>

#include <internal/util/sys/FluxLog.h>
#include <internal/util/sys/FluxSocket.h>
#include <internal/util/sys/FluxEndian.h>
#include <internal/util/sys/FluxString.h>

#include <internal/util/fluxavinfo.h>
#include <internal/util/buffer/FluxBuffer.h>

#include <internal/ssl/FluxSsl.h>


uint32_t flux_stun_encode_hmac2(char* hmac_buf, const int32_t hmac_buf_len,char** str)
{
	uint32_t ret=0;
	char buf[kRtpPacketSize];
	fluxrtc::ByteBuffer stream ;
	stream.reset(buf, sizeof(buf));

	stream.writeBe16(StunMessageIntegrity);
	stream.writeBe16(hmac_buf_len);
	stream.writeBytes(hmac_buf, hmac_buf_len);
	ret=stream.pos();
	*str=(char*)std::calloc(1,ret+1);
	std::memcpy(*str,stream.data(), ret);
	return ret;

}

uint32_t flux_stun_encode_fingerprint2(uint32_t crc32,char** str)
{
	uint32_t ret=0;
	char buf[kRtpPacketSize];
	fluxrtc::ByteBuffer stream ;
	stream.reset(buf, sizeof(buf));

	stream.writeBe16((int16_t)StunFingerprint);
	stream.writeBe16(4);
	stream.writeBe32(crc32);
	ret=stream.pos();
	*str=(char*)std::calloc(1,ret+1);
	std::memcpy(*str,stream.data(), ret);
	return ret;

}

uint32_t flux_stun_encode_hmac(fluxrtc::ByteBuffer *pstream,char* pwd,char** str)
{
	uint32_t ret=0;
	char buf[kRtpPacketSize];
	char hmac_buf[20] = {0};
	uint32_t  hmac_buf_len = 0;
	fluxrtc::ByteBuffer stream ;
	stream.reset(buf, sizeof(buf));

	if ((ret = fluxrtc::ssl::hmacEncode("sha1",
	                                    pwd ? std::string_view(pwd) : std::string_view{},
	                                    std::string_view(pstream->data(), pstream->pos()),
	                                    reinterpret_cast<uint8_t*>(hmac_buf),
	                                    hmac_buf_len)) != Flux_Ok) {
		return fluxrtc::log::errorCode(ret, "hmac encode failed");
	}

	stream.writeBe16(StunMessageIntegrity);
	stream.writeBe16(hmac_buf_len);
	stream.writeBytes(hmac_buf, hmac_buf_len);

	if (stream.pos() % 4 != 0) {
		static char padding[4] = {0};
		stream.writeBytes(padding, 4 - (stream.pos() % 4));
	}

	ret=stream.pos();
	*str=(char*)std::calloc(1,ret+1);
	std::memcpy(*str,stream.data(), ret);
	return ret;

}

uint32_t flux_stun_encode_fingerprint(fluxrtc::ByteBuffer *pstream,char** str)
{
	uint32_t ret=0,crc32;
	char buf[kRtpPacketSize];
	fluxrtc::ByteBuffer stream ;
	stream.reset(buf, sizeof(buf));

	//Fingerprint
	crc32 = fluxrtc::rtp::crc32Ieee(pstream->data(), pstream->pos(), 0)^ 0x5354554E;

	stream.writeBe16((int16_t)StunFingerprint);
	stream.writeBe16(4);
	stream.writeBe32(crc32);


	ret=stream.pos();
	*str=(char*)std::calloc(1,ret+1);
	std::memcpy(*str,stream.data(), ret);
	return ret;

}

uint32_t flux_stun_encode_lifetime(int32_t lifetime,char** str)
{
	uint32_t ret=0;
	char buf[kRtpPacketSize];
	fluxrtc::ByteBuffer stream ;
	stream.reset(buf, sizeof(buf));

	stream.writeBe16((int16_t)StunLifetime);
	stream.writeBe16(4);
	stream.writeBe32(lifetime);
	ret=stream.pos();
	*str=(char*)std::calloc(1,ret+1);

	std::memcpy(*str,stream.data(), ret);
	return ret;

}

uint32_t flux_stun_encode_channelNumber(uint16_t channelNum,char** str)
{
	uint16_t reserve=0;
	uint32_t ret=0;
	char buf[kRtpPacketSize];
	fluxrtc::ByteBuffer stream ;
	stream.reset(buf, sizeof(buf));

	stream.writeBe16((int16_t)StunChannelNumber);
	stream.writeBe16(4);
	stream.writeBe16(channelNum);
	stream.writeBe16(reserve);
	ret=stream.pos();
	*str=(char*)std::calloc(1,ret+1);

	std::memcpy(*str,stream.data(), ret);
	return ret;

}



uint32_t flux_stun_encode_realm(char* realm,char** str)
{
	uint32_t ret=0;
	char buf[kRtpPacketSize];
	fluxrtc::ByteBuffer stream ;
	stream.reset(buf, sizeof(buf));

	stream.writeBe16((int16_t)StunRealm);
	stream.writeBe16(std::strlen(realm));
	stream.writeBytes(realm, std::strlen(realm));


	if (stream.pos() % 4 != 0) {
		static char padding[4] = {0};
		stream.writeBytes(padding, 4 - (stream.pos() % 4));
	}
	ret=stream.pos();
	*str=(char*)std::calloc(1,ret+1);

	std::memcpy(*str,stream.data(), ret);
	return ret;
}


uint32_t flux_stun_encode_data(char* data,char** str)
{
	uint32_t ret=0;
	char buf[kRtpPacketSize];
	fluxrtc::ByteBuffer stream ;
	stream.reset(buf, sizeof(buf));

	stream.writeBe16((int16_t)StunData);
	stream.writeBe16(std::strlen(data));
	stream.writeBytes(data, std::strlen(data));


	if (stream.pos() % 4 != 0) {
		static char padding[4] = {0};
		stream.writeBytes(padding, 4 - (stream.pos() % 4));
	}
	ret=stream.pos();
	*str=(char*)std::calloc(1,ret+1);

	std::memcpy(*str,stream.data(), ret);
	return ret;
}


uint32_t flux_stun_encode_nonce(char* nonce,uint16_t len,char** str)
{
	uint32_t ret=0;
	char buf[kRtpPacketSize];
	fluxrtc::ByteBuffer stream ;
	stream.reset(buf, sizeof(buf));

	stream.writeBe16((int16_t)StunNonce);
	stream.writeBe16((int16_t)len);
	stream.writeBytes(nonce, len);


	if (stream.pos() % 4 != 0) {
		static char padding[4] = {0};
		stream.writeBytes(padding, 4 - (stream.pos() % 4));
	}
	ret=stream.pos();
	*str=(char*)std::calloc(1,ret+1);

	std::memcpy(*str,stream.data(), ret);
	return ret;
}

uint32_t flux_stun_encode_username(char* username,char** str)
{
	uint32_t ret=0;
	char buf[kRtpPacketSize];
	fluxrtc::ByteBuffer stream ;
	stream.reset(buf, sizeof(buf));

	stream.writeBe16(StunUsername);
	stream.writeBe16(std::strlen(username));
	stream.writeBytes(username, std::strlen(username));


	if (stream.pos() % 4 != 0) {
		static char padding[4] = {0};
		stream.writeBytes(padding, 4 - (stream.pos() % 4));
	}
	ret=stream.pos();
	*str=(char*)std::calloc(1,ret+1);

	std::memcpy(*str,stream.data(), ret);
	return ret;

}

uint32_t flux_stun_encode_password(char* password,char** str)
{
	uint32_t ret=0;
	char buf[kRtpPacketSize];
	fluxrtc::ByteBuffer stream ;
	stream.reset(buf, sizeof(buf));

	stream.writeBe16(StunPassword);
	stream.writeBe16(std::strlen(password));
	stream.writeBytes(password, std::strlen(password));


	if (stream.pos() % 4 != 0) {
		static char padding[4] = {0};
		stream.writeBytes(padding, 4 - (stream.pos() % 4));
	}
	ret=stream.pos();
	*str=(char*)std::calloc(1,ret+1);

	std::memcpy(*str,stream.data(), ret);
	return ret;
}

uint32_t flux_stun_encode_transport(uint8_t protocol,char** str)
{
	uint32_t ret=0;
	char tmp[4]={0};
	char buf[kRtpPacketSize];
	fluxrtc::ByteBuffer stream ;
	stream.reset(buf, sizeof(buf));

	tmp[0]=protocol;
	stream.writeBe16(StunRequestTransport);
	stream.writeBe16(4);
	stream.writeBytes(tmp, 4);


	ret=stream.pos();
	*str=(char*)std::calloc(1,ret+1);

	std::memcpy(*str,stream.data(), ret);
	return ret;
}

uint32_t flux_stun_encode_rtcusername(FluxStunPacket* pkt,char** str)
{
	uint32_t ret=0;
	fluxrtc::ByteBuffer stream ;
	char buf[kRtpPacketSize];
	stream.reset(buf, sizeof(buf));
	char username[128];
	std::memset(username,0,128);
	std::snprintf(username, sizeof(username), "%s:%s", pkt->remote_ufrag, pkt->local_ufrag);

	stream.writeBe16(StunUsername);
	stream.writeBe16(std::strlen(username));
	stream.writeBytes(username, std::strlen(username));


	if (stream.pos() % 4 != 0) {
		static char padding[4] = {0};
		stream.writeBytes(padding, 4 - (stream.pos() % 4));
	}
	ret=stream.pos();
	*str=(char*)std::calloc(1,ret+1);

	std::memcpy(*str,stream.data(), ret);
	return ret;
}


uint32_t flux_stun_encode_peer_address_ipv4(fluxrtc::net::IpAddress* addr,char** str)
{
	uint32_t ret=0;
	fluxrtc::ByteBuffer stream ;
	char buf[kRtpPacketSize];
	stream.reset(buf, sizeof(buf));
	stream.writeBe16(StunXorPeerAddress);
	stream.writeBe16(8);
	stream.writeU8(0); // ignore this bytes
	stream.writeU8(1); // ipv4 family
	stream.writeBe16((addr)->port() ^ (kStunMagicCookie >> 16));
	stream.writeBe32(flux_htonl((addr)->ipv4()) ^ kStunMagicCookie);
	ret=stream.pos();
	*str=(char*)std::calloc(1,ret+1);
	std::memcpy(*str,stream.data(), ret);
	return ret;

}

uint32_t flux_stun_encode_mapped_address_ipv4(FluxStunPacket* pkt,char** str)
{
	uint32_t ret=0;
	fluxrtc::ByteBuffer stream ;
	char buf[kRtpPacketSize];
	stream.reset(buf, sizeof(buf));
	stream.writeBe16(StunXorMappedAddress);
	stream.writeBe16(8);
	stream.writeU8(0); // ignore this bytes
	stream.writeU8(1); // ipv4 family
	stream.writeBe16((pkt->address).port() ^ (kStunMagicCookie >> 16));
	stream.writeBe32(flux_ntohl((pkt->address).ipv4()) ^ kStunMagicCookie);
	ret=stream.pos();
	*str=(char*)std::calloc(1,ret+1);
	std::memcpy(*str,stream.data(), ret);
	return ret;

}

int32_t flux_stun_encode_binding_request(FluxStunPacket* pkt, fluxrtc::ByteBuffer* stream,char* pwd,char* username,uint32_t username_len)
{
	int32_t err = Flux_Ok;

	stream->writeBe16(StunBindingRequest);
	stream->writeBe16(username_len);// +mapped_address_len);
	stream->writeBe32(kStunMagicCookie);
	stream->writeBytes(pkt->transcation_id, std::strlen(pkt->transcation_id));

	stream->writeBytes(username, username_len);

	char* randstr=(char*)std::calloc(1,32);//[16];

	//Priority
	fluxrtc::str::fillRandomDigits(randstr+1, 30);
	randstr[0]=9;
	uint32_t randint=std::atoi(randstr);
	stream->writeBe16(StunPriority);
	stream->writeBe16(4);
	stream->writeBe32(randint);
	//UseCandidate
	stream->writeBe16(StunUseCandidate);
	stream->writeBe16(0);

	//IceControlling
	std::memset(randstr,0,32);
	fluxrtc::str::fillRandomAlphaNum(randstr, 8);
	stream->writeBe16((int16_t)StunIceControlling);
	stream->writeBe16(8);
	stream->writeBytes(randstr, 8);
	std::free(randstr);
	randstr = nullptr;

	stream->data()[2] = ((stream->pos() - 20 + 20 + 4 ) & 0x0000FF00) >> 8;
	stream->data()[3] = ((stream->pos() - 20 + 20 + 4 ) & 0x000000FF);
#if Flux_Enable_Dtls
	char hmac_buf[20] = {0};
	uint32_t  hmac_buf_len = 0;
	if ((err = fluxrtc::ssl::hmacEncode("sha1",
	                                    pwd ? std::string_view(pwd) : std::string_view{},
	                                    std::string_view(stream->data(), stream->pos()),
	                                    reinterpret_cast<uint8_t*>(hmac_buf),
	                                    hmac_buf_len)) != Flux_Ok) {
		return fluxrtc::log::errorCode(err, "hmac encode failed");
	}

#else
	char hmac_buf[20]={0x07,0xd4,0x3d,0x32,0xa1,0xd4,0xc1,0xb1,0x9d,0xf5,0xb5,0x56,0xb5,0x56,0x6d,0x20,0x5a,0xda,0xa1,0xac};
	uint32_t  hmac_buf_len = 20;
#endif

	//MessageIntegrity
	char *hmac = NULL;
	uint32_t hmac_len = flux_stun_encode_hmac2(hmac_buf, hmac_buf_len, &hmac);
	stream->writeBytes(hmac, hmac_len);
	std::free(hmac);
	hmac = nullptr;

	stream->data()[2] = ((stream->pos() - 20 + 8) & 0x0000FF00) >> 8;
	stream->data()[3] = ((stream->pos() - 20 + 8) & 0x000000FF);

	//Fingerprint
	uint32_t crc32 = fluxrtc::rtp::crc32Ieee(stream->data(), stream->pos(), 0)^ 0x5354554E;

	char *fingerprint = NULL;
	uint32_t fingerprint_len = flux_stun_encode_fingerprint2(crc32,&fingerprint);
	stream->writeBytes(fingerprint, fingerprint_len);
	std::free(fingerprint);
	fingerprint = nullptr;

	stream->data()[2] = ((stream->pos() - 20) & 0x0000FF00) >> 8;
	stream->data()[3] = ((stream->pos() - 20) & 0x000000FF);


	return err;
}



int32_t flux_stun_encode_binding_response(FluxStunPacket* pkt,char* pwd, fluxrtc::ByteBuffer* stream)
{
	int32_t err = Flux_Ok;

	char* property_username=NULL;
	uint32_t property_username_len=flux_stun_encode_rtcusername(pkt,&property_username);
	char* mapped_address=NULL;

	uint32_t mapped_address_len=flux_stun_encode_mapped_address_ipv4(pkt,&mapped_address);

	stream->writeBe16(StunBindingSuccessResponse);
	stream->writeBe16(property_username_len + mapped_address_len);
	stream->writeBe32(kStunMagicCookie);
	stream->writeBytes(pkt->transcation_id, 12);
	stream->writeBytes(property_username, property_username_len);
	stream->writeBytes(mapped_address, mapped_address_len);

	std::free(property_username);
	property_username = nullptr;
	std::free(mapped_address);
	mapped_address = nullptr;
	stream->data()[2] = ((stream->pos() - 20 + 20 + 4) & 0x0000FF00) >> 8;
	stream->data()[3] = ((stream->pos() - 20 + 20 + 4) & 0x000000FF);

#if Flux_Enable_Dtls
	char hmac_buf[20] = {0};
	uint32_t  hmac_buf_len = 0;
	if ((err = fluxrtc::ssl::hmacEncode("sha1",
	                                    pwd ? std::string_view(pwd) : std::string_view{},
	                                    std::string_view(stream->data(), stream->pos()),
	                                    reinterpret_cast<uint8_t*>(hmac_buf),
	                                    hmac_buf_len)) != Flux_Ok) {
		return fluxrtc::log::errorCode(err, "hmac encode failed");
	}
#else
	char hmac_buf[20]={0x07,0xd4,0x3d,0x32,0xa1,0xd4,0xc1,0xb1,0x9d,0xf5,0xb5,0x56,0xb5,0x56,0x6d,0x20,0x5a,0xda,0xa1,0xac};
	uint32_t  hmac_buf_len = 20;
#endif

	char* hmac =NULL;
	uint32_t hmac_len=flux_stun_encode_hmac2(hmac_buf, hmac_buf_len,&hmac);
	stream->writeBytes(hmac, hmac_len);
	std::free(hmac);
	hmac = nullptr;

	stream->data()[2] = ((stream->pos() - 20 + 8) & 0x0000FF00) >> 8;
	stream->data()[3] = ((stream->pos() - 20 + 8) & 0x000000FF);

	uint32_t crc32 = fluxrtc::rtp::crc32Ieee(stream->data(), stream->pos(), 0) ^ 0x5354554E;

	char* fingerprint =NULL;
	uint32_t fingerprint_len=flux_stun_encode_fingerprint2(crc32,&fingerprint);
	stream->writeBytes(fingerprint, fingerprint_len);
	std::free(fingerprint);
	fingerprint = nullptr;

	stream->data()[2] = ((stream->pos() - 20) & 0x0000FF00) >> 8;
	stream->data()[3] = ((stream->pos() - 20) & 0x000000FF);

	return err;
}


int32_t flux_stun_getResponseStunPacket(void* psession,char* tid,fluxrtc::net::IpAddress* remote_addr,char** responseStr,int32_t* responseLen){
	FluxRtcSession* session=(FluxRtcSession*)psession;
	char s[1024] = { 0 };
	fluxrtc::ByteBuffer stream;
	stream.reset(s, 1024);
	FluxStunPacket packet;
	std::memset(&packet,0,sizeof(FluxStunPacket));

	(packet.address) = (*(remote_addr));

	std::memcpy(packet.transcation_id,tid,12);
	std::strcpy(packet.local_ufrag,session->ice.session.local_ufrag);
	std::strcpy(packet.remote_ufrag,session->ice.session.remote_ufrag);

	flux_stun_encode_binding_response(&packet,session->ice.session.localIcePwd,&stream);
	int32_t len=stream.pos();
	char* p=(char*)std::malloc(len);
	std::memcpy(p,stream.data(),len);
	*responseStr=p;
	*responseLen=len;
	return Flux_Ok;
}

int32_t flux_stun_createResponseStunPacket(FluxStunPacket* request,fluxrtc::net::IpAddress* address,FluxIpFamilyType familyType,void* psession){
	FluxRtcSession* session=(FluxRtcSession*)psession;
	char s[1024] = { 0 };
	fluxrtc::ByteBuffer stream;
	stream.reset(s, 1024);
	FluxStunPacket packet;
	std::memset(&packet,0,sizeof(FluxStunPacket));

	(packet.address) = (*(address));

	std::memcpy(packet.transcation_id,request->transcation_id,12);
	std::strcpy(packet.local_ufrag,session->ice.session.local_ufrag);
	std::strcpy(packet.remote_ufrag,session->ice.session.remote_ufrag);

	flux_stun_encode_binding_response(&packet,session->ice.session.localIcePwd,&stream);

	return session->context.sock->write(stream.data(), stream.pos());
}




int32_t flux_decode_stun(FluxStunPacket* pkt,char* buf, const int32_t nb_buf)
{
	uint16_t message_len;
	int32_t err = Flux_Ok;
	char magic_cookie[4] ;
	fluxrtc::ByteBuffer stream ;
	stream.reset(buf, nb_buf);


	if (stream.left() < 20) {
		return fluxrtc::log::errorCode(ERROR_RTC_STUN, "ERROR_RTC_STUN invalid stun packet, size=%d", stream.capacity());
	}

	pkt->message_type = stream.readBe16();
	message_len = stream.readBe16();

	stream.readBytes(magic_cookie, 4);


	stream.readBytes(pkt->transcation_id, 12);

	if (nb_buf != 20 + message_len) {
		return fluxrtc::log::errorCode(ERROR_RTC_STUN, "ERROR_RTC_STUN invalid stun packet, message_len=%d, nb_buf=%d", message_len, nb_buf);
	}

	while (stream.left() >= 4) {
		uint16_t type = stream.readBe16();
		uint16_t len = stream.readBe16();

		if (stream.left()  < len) {
			return fluxrtc::log::errorCode(ERROR_RTC_STUN, "invalid stun packet");
		}


		char* val=(char*)std::calloc(len+1,1);
		stream.readBytes(val, len);
		// padding
		if (len % 4 != 0) {
			stream.skip(4 - (len % 4));
		}

		switch (type) {
		case StunUsername: {
			std::memcpy(pkt->username,val,len);
			char* p = strtok(val,":");
			if(p) {
				std::strcpy(pkt->local_ufrag,p);
				p=strtok(NULL,":");
				if(p) {
					std::strcpy(pkt->remote_ufrag ,p);
				}
			}
			break;
		}

		case StunUseCandidate: {
			pkt->use_candidate = fluxtrue;
			//fluxrtc::log::trace("stun use-candidate");
			break;
		}
		case StunXorMappedAddress:{
			if(*(val+1)==1){
				const uint16_t portHost = fluxrtc::endian::getBe16((uint8_t*)val+2) ^ ((uint16_t)(kStunMagicCookie >> 16));
				const uint32_t ipHost = fluxrtc::endian::getBe32((uint8_t*)val+4) ^ kStunMagicCookie;
				pkt->address.setIPv4Network(flux_ntohl(ipHost), flux_ntohs(portHost));
			}
			break;
		}
		// @see: https://tools.ietf.org/html/draft-ietf-ice-rfc5245bis-00#section-5.1.2
		// One agent full, one lite:  The full agent MUST take the controlling
		// role, and the lite agent MUST take the controlled role.  The full
		// agent will form check lists, run the ICE state machines, and
		// generate connectivity checks.
		case StunIceControlled: {
			pkt->ice_controlled = fluxtrue;
			break;
		}

		case StunIceControlling: {
			pkt->ice_controlling = fluxtrue;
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


int32_t flux_decode_rtcstun(FluxStunPacket* pkt,char* buf, const int32_t nb_buf)
{
	uint16_t message_len;
	int32_t err = Flux_Ok;
	char magic_cookie[4] ;
	fluxrtc::ByteBuffer stream ;
	stream.reset(buf, nb_buf);


	if (stream.left() < 20) {
		return fluxrtc::log::errorCode(ERROR_RTC_STUN, "ERROR_RTC_STUN invalid stun packet, size=%d", stream.capacity());
	}

	pkt->message_type = stream.readBe16();
	message_len = stream.readBe16();

	stream.readBytes(magic_cookie, 4);

	stream.readBytes(pkt->transcation_id, 12);

	if (nb_buf != 20 + message_len) {
		return fluxrtc::log::errorCode(ERROR_RTC_STUN, "ERROR_RTC_STUN invalid stun packet, message_len=%d, nb_buf=%d", message_len, nb_buf);
	}

	while (stream.left() >= 4) {
		uint16_t type = stream.readBe16();
		uint16_t len = stream.readBe16();

		if (stream.left()  < len) {
			return fluxrtc::log::errorCode(ERROR_RTC_STUN, "invalid stun packet");
		}

		char* val=(char*)std::calloc(len+1,1);
		stream.readBytes(val, len);

		// padding
		if (len % 4 != 0) {
			stream.skip(4 - (len % 4));
		}

		switch (type) {
		case StunUsername: {
			std::memcpy(pkt->username,val,len);
			char* p = strtok(val,":");
			if(p) {
				std::strcpy(pkt->local_ufrag,p);
				p=strtok(NULL,":");
				if(p) {
					std::strcpy(pkt->remote_ufrag ,p);
				}
			}
			break;
		}

		case StunUseCandidate: {
			pkt->use_candidate = fluxtrue;
			break;
		}
		//case StunMappedAddress:
		//case StunXorPeerAddress:
		case StunXorMappedAddress:{
			if(*(val+1)==1){
				const uint16_t portHost = fluxrtc::endian::getBe16((uint8_t*)val+2) ^ ((uint16_t)(kStunMagicCookie >> 16));
				const uint32_t ipHost = fluxrtc::endian::getBe32((uint8_t*)val+4) ^ kStunMagicCookie;
				pkt->address.setIPv4Network(flux_ntohl(ipHost), flux_ntohs(portHost));
			}
			break;
		}
		// @see: https://tools.ietf.org/html/draft-ietf-ice-rfc5245bis-00#section-5.1.2
		// One agent full, one lite:  The full agent MUST take the controlling
		// role, and the lite agent MUST take the controlled role.  The full
		// agent will form check lists, run the ICE state machines, and
		// generate connectivity checks.
		case StunIceControlled: {
			pkt->ice_controlled = fluxtrue;
			break;
		}

		case StunIceControlling: {
			pkt->ice_controlling = fluxtrue;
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



int32_t flux_stun_encode_binding_request2(FluxStunPacket* pkt, fluxrtc::ByteBuffer* stream,char* pwd,char* username,uint32_t username_len){
	int32_t err = Flux_Ok;
	char* randstr;
	//stream->writeBe16(BindingRequest);
	stream->writeBe16(pkt->message_type);
	stream->writeBe16(username_len);// +mapped_address_len);
	stream->writeBe32(kStunMagicCookie);
	stream->writeBytes(pkt->transcation_id, std::strlen(pkt->transcation_id));
	stream->writeBytes(username, username_len);

	randstr=(char*)std::calloc(1,32);//[16];

	//Priority
	fluxrtc::str::fillRandomDigits(randstr+1, 30);
	randstr[0]=9;
	uint32_t randint=std::atoi(randstr);
	stream->writeBe16(StunPriority);
	stream->writeBe16(4);
	stream->writeBe32(randint);

	//IceControlling
	std::memset(randstr,0,32);
	fluxrtc::str::fillRandomAlphaNum(randstr, 8);
	stream->writeBe16((int16_t)StunIceControlling);
	stream->writeBe16(8);
	stream->writeBytes(randstr, 8);
	std::free(randstr);
	randstr = nullptr;

	stream->data()[2] = ((stream->pos() - 20 + 20 + 4 ) & 0x0000FF00) >> 8;
	stream->data()[3] = ((stream->pos() - 20 + 20 + 4 ) & 0x000000FF);

	char hmac_buf[20] = {0};
	uint32_t  hmac_buf_len = 0;
	if ((err = fluxrtc::ssl::hmacEncode("sha1",
	                                    pwd ? std::string_view(pwd) : std::string_view{},
	                                    std::string_view(stream->data(), stream->pos()),
	                                    reinterpret_cast<uint8_t*>(hmac_buf),
	                                    hmac_buf_len)) != Flux_Ok) {
		return fluxrtc::log::errorCode(err, "hmac encode failed");
	}



	//MessageIntegrity
	char *hmac = NULL;
	uint32_t hmac_len = flux_stun_encode_hmac2(hmac_buf, hmac_buf_len, &hmac);
	stream->writeBytes(hmac, hmac_len);
	std::free(hmac);
	hmac = nullptr;

	stream->data()[2] = ((stream->pos() - 20 + 8) & 0x0000FF00) >> 8;
	stream->data()[3] = ((stream->pos() - 20 + 8) & 0x000000FF);



	char *fingerprint = NULL;
	uint32_t crc32 = fluxrtc::rtp::crc32Ieee(stream->data(), stream->pos(), 0)^ 0x5354554E;
	uint32_t fingerprint_len = flux_stun_encode_fingerprint2(crc32,&fingerprint);
	stream->writeBytes(fingerprint, fingerprint_len);
	std::free(fingerprint);
	fingerprint = nullptr;

	stream->data()[2] = ((stream->pos() - 20) & 0x0000FF00) >> 8;
	stream->data()[3] = ((stream->pos() - 20) & 0x000000FF);


	return err;
}

int32_t flux_stun_getRequestStunPacket(void* psession,char* tid,char* ice_pwd,char** requestStr,int32_t* requestLen){
	int32_t len;
	uint32_t property_username_len;
	char* buffer;
	char* property_username=NULL;
	FluxRtcSession* session=(FluxRtcSession*)psession;

	char str[1024] = { 0 };
	fluxrtc::ByteBuffer stream;
	FluxStunPacket packet;

	stream.reset(str, 1024);
	std::memset(&packet,0,sizeof(FluxStunPacket));

	packet.message_type=StunBindingRequest;
	std::strcpy(packet.local_ufrag,session->ice.session.local_ufrag);
	std::strcpy(packet.remote_ufrag,session->ice.session.remote_ufrag);

	std::strcpy(packet.transcation_id,tid);


	property_username_len=flux_stun_encode_rtcusername(&packet,&property_username);

	flux_stun_encode_binding_request(&packet,&stream,ice_pwd,property_username,property_username_len);
	std::free(property_username);
	property_username = nullptr;

	len=stream.pos();
	buffer=(char*)std::malloc(len);
	std::memcpy(buffer,stream.data(),len);
	*requestStr=buffer;
	*requestLen=len;
	return Flux_Ok;
}

int32_t flux_stun_createRequestStunPacket(void* psession,char* ice_pwd){
	FluxRtcSession* session=(FluxRtcSession*)psession;
	char s[1024] = { 0 };
	fluxrtc::ByteBuffer stream;
	stream.reset(s, 1024);
	char tid[13];
	std::memset(tid,0,13);
	fluxrtc::str::fillRandomAlphaNum(tid, 12);


	FluxStunPacket packet;
	std::memset(&packet,0,sizeof(FluxStunPacket));
	packet.message_type=StunBindingRequest;
	std::strcpy(packet.local_ufrag,session->ice.session.local_ufrag);
	std::strcpy(packet.remote_ufrag,session->ice.session.remote_ufrag);

	std::strcpy(packet.transcation_id,tid);


	char* property_username=NULL;
	uint32_t property_username_len=flux_stun_encode_rtcusername(&packet,&property_username);

	flux_stun_encode_binding_request(&packet,&stream,ice_pwd,property_username,property_username_len);
	std::free(property_username);
	property_username = nullptr;
	//add session stun data
	session->ice.setRequestStunData(stream.data(), stream.pos());

	return Flux_Ok;
}

int32_t flux_stun_encode(FluxStunMessageType stunType,fluxrtc::ByteBuffer* stream,char* username,char* ice_pwd){


	char tid[13];
	std::memset(tid,0,13);
	fluxrtc::str::fillRandomAlphaNum(tid, 12);

	FluxStunPacket packet;
	std::memset(&packet,0,sizeof(FluxStunPacket));
	packet.message_type=stunType;;

	std::strcpy(packet.transcation_id,tid);

	char* property_username=NULL;
	uint32_t property_username_len=flux_stun_encode_rtcusername(&packet,&property_username);
	flux_stun_encode_binding_request2(&packet,stream,ice_pwd,property_username,property_username_len);
	std::free(property_username);
	property_username = nullptr;

	return Flux_Ok;
}


int32_t flux_stun_encode_request(fluxrtc::ByteBuffer* stream,char* username,char* ice_pwd){

	return flux_stun_encode(StunBindingRequest,stream,username,ice_pwd);
}


int32_t flux_turn_encode_header(FluxStunPacket* pkt, fluxrtc::ByteBuffer* stream,int32_t len){

	stream->writeBe16(pkt->message_type);
	stream->writeBe16(len);//
	stream->writeBe32(kStunMagicCookie);
	fluxrtc::str::fillRandomAlphaNum(pkt->transcation_id, FluxStunTranscationIdLen);
	stream->writeBytes(pkt->transcation_id, std::strlen(pkt->transcation_id));

	return Flux_Ok;
}


int32_t FluxRtcStun::encodeStunServer(fluxrtc::ByteBuffer* stream, char* username, char* ice_pwd) {
	return flux_stun_encode_request(stream, username, ice_pwd);
}

int32_t FluxRtcStun::decodeStunServer(FluxStunPacket* pkt, char* buf, int32_t nb_buf) {
	return flux_decode_rtcstun(pkt, buf, nb_buf);
}

int32_t FluxRtcStun::decode(FluxStunPacket* pkt, char* buf, int32_t nb_buf) {
	return flux_decode_stun(pkt, buf, nb_buf);
}

int32_t FluxRtcStun::createResponseStunPacket(FluxStunPacket* request, fluxrtc::net::IpAddress* address,
                                              FluxIpFamilyType familyType, void* session) {
	return flux_stun_createResponseStunPacket(request, address, familyType, session);
}

int32_t FluxRtcStun::createRequestStunPacket(void* psession, char* ice_pwd) {
	return flux_stun_createRequestStunPacket(psession, ice_pwd);
}

int32_t FluxRtcStun::getRequestStunPacket(void* psession, char* tid, char* ice_pwd,
                                          char** requestStr, int32_t* requestLen) {
	return flux_stun_getRequestStunPacket(psession, tid, ice_pwd, requestStr, requestLen);
}

int32_t FluxRtcStun::getResponseStunPacket(void* psession, char* tid, fluxrtc::net::IpAddress* remoteAddr,
                                           char** reponseStr, int32_t* responseLen) {
	return flux_stun_getResponseStunPacket(psession, tid, remoteAddr, reponseStr, responseLen);
}

int32_t FluxStunLib::encodeHeader(FluxStunPacket* pkt, fluxrtc::ByteBuffer* stream, int32_t len) {
	return flux_turn_encode_header(pkt, stream, len);
}

uint32_t FluxStunLib::encodeUsername(char* username, char** str) {
	return flux_stun_encode_username(username, str);
}

uint32_t FluxStunLib::encodePassword(char* password, char** str) {
	return flux_stun_encode_password(password, str);
}

uint32_t FluxStunLib::encodeTransport(uint8_t protocol, char** str) {
	return flux_stun_encode_transport(protocol, str);
}

uint32_t FluxStunLib::encodeData(char* data, char** str) {
	return flux_stun_encode_data(data, str);
}

uint32_t FluxStunLib::encodeRealm(char* realm, char** str) {
	return flux_stun_encode_realm(realm, str);
}

uint32_t FluxStunLib::encodeNonce(char* nonce, uint16_t len, char** str) {
	return flux_stun_encode_nonce(nonce, len, str);
}

uint32_t FluxStunLib::encodeLifetime(int32_t lifetime, char** str) {
	return flux_stun_encode_lifetime(lifetime, str);
}

uint32_t FluxStunLib::encodeChannelNumber(uint16_t channelNum, char** str) {
	return flux_stun_encode_channelNumber(channelNum, str);
}

uint32_t FluxStunLib::encodePeerAddressIpv4(fluxrtc::net::IpAddress* addr, char** str) {
	return flux_stun_encode_peer_address_ipv4(addr, str);
}

uint32_t FluxStunLib::encodeHmac(fluxrtc::ByteBuffer* pstream, char* pwd, char** str) {
	return flux_stun_encode_hmac(pstream, pwd, str);
}

uint32_t FluxStunLib::encodeFingerprint(fluxrtc::ByteBuffer* pstream, char** str) {
	return flux_stun_encode_fingerprint(pstream, str);
}

uint32_t FluxStunLib::encodeMappedAddressIpv4(FluxStunPacket* pkt, char** str) {
	return flux_stun_encode_mapped_address_ipv4(pkt, str);
}

int32_t FluxStunLib::encodeRequest(fluxrtc::ByteBuffer* stream, char* username, char* ice_pwd) {
	return flux_stun_encode_request(stream, username, ice_pwd);
}



