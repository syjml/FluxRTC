//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#ifndef FluxStreamType_FluxStreamType_H_
#define FluxStreamType_FluxStreamType_H_

#include <internal/util/fluxavinfo.h>

#ifdef __cplusplus

class FluxMediaConfigCallback {
public:
	FluxMediaConfigCallback() {};
	virtual ~FluxMediaConfigCallback() {};
	virtual void setMediaConfig(int32_t puid, FluxAudioParam *audio,
			FluxVideoParam *video)=0;
};

class FluxSendRequestCallback {
public:
	FluxSendRequestCallback() {};
	virtual ~FluxSendRequestCallback() {};
	virtual void sendRequest(int32_t puid, uint32_t ssrc,
			FluxRequestType req)=0;
};

#endif

#endif
