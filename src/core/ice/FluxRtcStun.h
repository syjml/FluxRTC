//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#ifndef FluxStunPacket_H__
#define FluxStunPacket_H__

#include <internal/util/sys/FluxSsrc.h>
#include <internal/util/sys/FluxSocket.h>
#include <internal/util/fluxrtptype.h>
#include <internal/util/buffer/FluxBuffer.h>

#include <cstdint>

// @see: https://tools.ietf.org/html/rfc5389
// The magic cookie field MUST contain the fixed value 0x2112A442 in network byte order
#define kStunMagicCookie (uint32_t)0x2112A442
#define FluxStunTranscationIdLen 12
#define FluxStunIpv6Len 16

typedef enum FluxStunMessageType {
	// see @ https://tools.ietf.org/html/rfc3489#section-11.1
	StunBindingRequest = 0x0001,
	StunSharedSecretRequest = 0x0002,
	StunAllocate = 0x0003,
	StunRefresh = 0x0004,
	StunSend = 0x0006,
	StunTData = 0x0007,
	StunPermission = 0x0008,
	StunChannelBindingRequest = 0x0009,
	StunBindingIndication = 0x0011,
	StunSendIndication = 0x0016,
	StunDataIndication = 0x0017,
	StunBindingSuccessResponse = 0x0101,
	StunSharedSecretResponse = 0x0102,
	StunAllocateSuccessResponse = 0x0103,
	StunRefreshteSuccessResponse = 0x0104,
	StunPermissionSuccessResponse = 0x0108,
	StunChannelBindSuccessResponse = 0x0109,

	StunBindingErrorResponse = 0x0111,
	StunSharedSecretErrorResponse = 0x0112,
	StunAllocateErrorResponse = 0x0113,
	StunRefreshErrorResponse = 0x0114,
	StunPermissionErrorResponse = 0x0118,
	StunChannelBindErrorResponse = 0x0119
} FluxStunMessageType;

typedef enum {
	// see @ https://tools.ietf.org/html/rfc3489#section-11.2
	// see @ https://tools.ietf.org/html/rfc5389#section-18.2
	StunMappedAddress = 0x0001,
	StunResponseAddress = 0x0002,
	StunChangeRequest = 0x0003,
	StunSourceAddress = 0x0004,
	StunChangedAddress = 0x0005,
	StunUsername = 0x0006,
	StunPassword = 0x0007,
	StunMessageIntegrity = 0x0008,
	StunErrorCode = 0x0009,
	StunUnknownAttributes = 0x000A,
	StunReflectedFrom = 0x000B,
	StunChannelNumber = 0x000C,
	StunLifetime = 0x000D,

	StunXorPeerAddress = 0x0012,
	StunData = 0x0013,
	StunRealm = 0x0014,
	StunNonce = 0x0015,
	StunXorRelayedAddress = 0x0016,
	StunRequestTransport = 0x0019,

	StunXorMappedAddress = 0x0020,
	StunSoftware = 0x8022,
	StunAlternateServer = 0x8023,
	StunFingerprint = 0x8028,

	StunPriority = 0x0024,
	StunUseCandidate = 0x0025,
	StunIceControlled = 0x8029,
	StunIceControlling = 0x802A,
} FluxStunMessageAttribute;

struct FluxStunPacket {
	uint16_t message_type = 0;
	int16_t use_candidate = 0;
	int16_t ice_controlled = 0;
	int16_t ice_controlling = 0;
	fluxrtc::net::IpAddress address{};

	char local_ufrag[16]{};
	char remote_ufrag[32]{};
	char transcation_id[13]{};
	char username[32]{};
};

class FluxRtcStun {
public:
	FluxRtcStun() = default;
	~FluxRtcStun() = default;

	static int32_t encodeStunServer(fluxrtc::ByteBuffer* stream, char* username, char* ice_pwd);
	static int32_t decodeStunServer(FluxStunPacket* pkt, char* buf, int32_t nb_buf);
	static int32_t decode(FluxStunPacket* pkt, char* buf, int32_t nb_buf);
	static int32_t createResponseStunPacket(FluxStunPacket* request, fluxrtc::net::IpAddress* address,
	                                        FluxIpFamilyType familyType, void* session);
	static int32_t createRequestStunPacket(void* psession, char* ice_pwd);
	static int32_t getRequestStunPacket(void* psession, char* tid, char* ice_pwd,
	                                    char** requestStr, int32_t* requestLen);
	static int32_t getResponseStunPacket(void* psession, char* tid, fluxrtc::net::IpAddress* remoteAddr,
	                                     char** reponseStr, int32_t* responseLen);

	FluxStunPacket packet{};
};

class FluxStunLib {
public:
	FluxStunLib() = default;
	~FluxStunLib() = default;

	static int32_t encodeHeader(FluxStunPacket* pkt, fluxrtc::ByteBuffer* stream, int32_t len);
	static uint32_t encodeUsername(char* username, char** str);
	static uint32_t encodePassword(char* password, char** str);
	static uint32_t encodeTransport(uint8_t protocol, char** str);
	static uint32_t encodeData(char* data, char** str);
	static uint32_t encodeRealm(char* realm, char** str);
	static uint32_t encodeNonce(char* nonce, uint16_t len, char** str);
	static uint32_t encodeLifetime(int32_t lifetime, char** str);
	static uint32_t encodeChannelNumber(uint16_t channelNum, char** str);
	static uint32_t encodePeerAddressIpv4(fluxrtc::net::IpAddress* addr, char** str);
	static uint32_t encodeHmac(fluxrtc::ByteBuffer* pstream, char* pwd, char** str);
	static uint32_t encodeFingerprint(fluxrtc::ByteBuffer* pstream, char** str);
	static uint32_t encodeMappedAddressIpv4(FluxStunPacket* pkt, char** str);
	static int32_t encodeRequest(fluxrtc::ByteBuffer* stream, char* username, char* ice_pwd);
};

#endif
