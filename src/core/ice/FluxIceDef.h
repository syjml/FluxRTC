//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//

#ifndef SRC_FLUXICE_FLUXICEDEF_H_
#define SRC_FLUXICE_FLUXICEDEF_H_
#include <internal/util/sys/FluxSocket.h>
typedef struct{
	fluxbool stunRequestOk;
	FluxIpFamilyType familyType;
	int32_t serverPort;

	fluxrtc::net::IpAddress stunAddress;
	fluxrtc::net::IpAddress turnAddress;

	char username[64];
	char password[64];
	char serverIp[64];
}FluxIceServer;



#endif /* SRC_FLUXICE_FLUXICEDEF_H_ */
