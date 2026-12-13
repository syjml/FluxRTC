//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#ifndef SRC_FLUXRTC_FLUXPLAYTRACKH_H_
#define SRC_FLUXRTC_FLUXPLAYTRACKH_H_

#include <rtc/FluxRtcContext.h>

#include <rtp/FluxRtpPacket.h>
#include <rtp/FluxRtpFUAPayload.h>
#include <rtp/FluxRtpSTAPPayload.h>

#include <internal/util/sys/FluxSsrc.h>
#include <rtc/FluxRtcStream.h>

#include <internal/stream/FluxStreamType.h>

inline constexpr uint64_t kMinPliIntervalMs = 300;

#define flux_cache_index(x) 	 ((x)&FLUX_RTC_RECV_BUFFER_COUNT2)

typedef struct  {
	fluxbool in_use;
	fluxbool end;
	uint16_t sn;
	uint32_t ts;
	int32_t nalu_type;
	int32_t nb;
	FuaH264DataCache fua2;
	char *payload;
} FluxH264PacketCache;

typedef struct  {
	uint16_t header_sn;
	uint16_t lost_sn;
	int32_t hasReceiveStap;
	int32_t uid;
	int32_t hasRequestKeyframe;
	uint64_t lastPliRequestMs;
	int64_t key_frame_ts;

	FluxRtpSTAPData stapData;
	fluxrtc::ByteBuffer buf;
	FluxFrame videoFrame;
	char *video_buffer;
	FluxH264PacketCache cache_video_pkts[FLUX_RTC_RECV_BUFFER_COUNT];

} FluxPullTrackH264;

typedef struct  {
	fluxbool in_use;
	fluxbool end;
	uint16_t sn;
	uint32_t ts;
	int32_t nalu_type;
	int32_t nb;
	FuaH265DataCache fua2;
	char *payload;
} FluxH265PacketCache;




typedef struct  {
	uint16_t header_sn;
	uint16_t lost_sn;
	int32_t hasReceiveStap;
	int64_t key_frame_ts;

	int32_t uid;
	//uint32_t ssrc;
	uint32_t hasRequestKeyframe;
	uint64_t lastPliRequestMs;

	char *video_buffer;
	FluxRtpSTAPData stapData;
	fluxrtc::ByteBuffer buf;
	FluxFrame videoFrame;
	FluxH265PacketCache cache_video_pkts[FLUX_RTC_RECV_BUFFER_COUNT];
} FluxPullTrackH265;




#endif /* SRC_FLUXRTC_FLUXPLAYTRACKH_H_ */
