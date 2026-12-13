//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#ifndef INCLUDE_FLUXUTIL_FLUXTYPE_H_
#define INCLUDE_FLUXUTIL_FLUXTYPE_H_
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <internal/flux_config.h>
#include <internal/util/fluxunistd.h>
#include <internal/util/fluxerrorcode.h>


#define Flux_Server_Srs 0
#define Flux_Server_Zlm 1
#define Flux_Server_P2p 7
#define Flux_Server_Whip_Whep 9


#define Flux_Rtmp 0
#define Flux_Srt 1
#define Flux_Webrtc 2

#define fluxbool int32_t
#define fluxtrue 1
#define fluxfalse 0

#define flux_min(a, b) (((a) < (b))? (a) : (b))
#define flux_max(a, b) (((a) < (b))? (b) : (a))


#define FLUX_UTIME_MILLISECONDS 1000
#define FLUX_UTIME_SECONDS 		1000000
#if Flux_Enable_Embbed
#define FLUX_VIDEO_ENCODE_BUFFER_LEN 1024 * 512
#define FLUX_RTC_RECV_BUFFER_COUNT 512
#define FLUX_RTC_RECV_BUFFER_COUNT2 511
#else
#define FLUX_VIDEO_ENCODE_BUFFER_LEN 1024 * 1024
#define FLUX_RTC_RECV_BUFFER_COUNT 1024
#define FLUX_RTC_RECV_BUFFER_COUNT2 1023
#endif
#define FLUX_GET_RECV_BUFFER_INDEX(x) 	 x&FLUX_RTC_RECV_BUFFER_COUNT2

#define Flux_AV1_Name "AV1X"

#define FLUXALIGN(x, a) (((x)+(a)-1)&~((a)-1))
#define FLUX_INADDR_ANY 0x00000000
typedef enum{
	Flux_Socket_Protocol_Udp,
	Flux_Socket_Protocol_Tcp
}FluxSocketProtocol;

typedef enum {
	Flux_IpFamilyType_IPV4,
	Flux_IpFamilyType_IPV6
} FluxIpFamilyType;




#endif /* INCLUDE_FLUXUTIL_FLUXTYPE_H_ */
