//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#ifndef SRC_FLUXRTC_FLUXPUSHH_H_
#define SRC_FLUXRTC_FLUXPUSHH_H_
#include <rtc/FluxRtcContext.h>

#include <rtp/FluxRtp.h>
#include <rtp/FluxRtpBuffer.h>
#include <rtp/FluxRtpPacket.h>
#include <rtp/FluxRtpRawPayload.h>
#include <rtp/FluxRtpSTAPPayload.h>
#include <rtp/FluxRtpFUAPayload.h>

typedef struct {
	uint16_t audioSeq;
	uint32_t audioSsrc;
	char* audioBuffer;
	FluxRtpBuffer *audioRtpBuffer;
	FluxRtpRawData audioRawData;
    fluxrtc::ByteBuffer buf;
	FluxRtpPacket audioRawPacket;
}FluxPushAudioRtp;

typedef struct {
	uint16_t videoSeq;
	uint16_t twccSeq;
	uint32_t videoSsrc;

	char* videoBuf;
	FluxRtpBuffer *videoRtpBuffer;
	FluxFuaH264Data videoFua2Data;
	FluxRtpRawData videoRawData;

	FluxRtpSTAPData stapData;
    fluxrtc::ByteBuffer buf;
#if Flux_Enable_TWCC
    FluxRtpExtensions rtpExtension;
#endif
	FluxRtpPacket videoFuaPacket;
	FluxRtpPacket videoRawPacket;
	FluxRtpPacket videoStapPacket;

}FluxPushH264Rtp;

typedef struct {
	uint16_t videoSeq;
	uint16_t twccSeq;
	uint32_t videoSsrc;

	char* videoBuf;
	FluxRtpBuffer *videoRtpBuffer;

	FluxFuaH265Data videoFua2Data;
	FluxRtpRawData videoRawData;
	FluxRtpSTAPData stapData;
	fluxrtc::ByteBuffer buf;
#if Flux_Enable_TWCC
	FluxRtpExtensions rtpExtension;
#endif
	FluxRtpPacket videoFuaPacket;
	FluxRtpPacket videoRawPacket;
	FluxRtpPacket videoStapPacket;
}FluxPushH265Rtp;


typedef struct {
	uint16_t videoSeq;
	uint16_t twccSeq;
	uint32_t videoSsrc;

	char* videoBuf;
	FluxRtpBuffer *videoRtpBuffer;
	FluxFuaH264Data videoFua2Data;
	FluxRtpRawData videoRawData;

	FluxRtpSTAPData stapData;
    fluxrtc::ByteBuffer buf;
#if Flux_Enable_TWCC
    FluxRtpExtensions rtpExtension;
#endif
	FluxRtpPacket videoFuaPacket;
	FluxRtpPacket videoRawPacket;
	FluxRtpPacket videoStapPacket;

}FluxPushAV1Rtp;

typedef struct {
	uint16_t videoSeq;
	uint16_t twccSeq;
	uint32_t videoSsrc;
	char* videoBuf;
	FluxRtpBuffer *videoRtpBuffer;

	FluxFuaH264Data videoFua2Data;
	FluxRtpRawData videoRawData;

    fluxrtc::ByteBuffer buf;
#if Flux_Enable_TWCC
    FluxRtpExtensions rtpExtension;
#endif
	FluxRtpPacket videoFuaPacket;
	FluxRtpPacket videoRawPacket;

}FluxPushMjpegRtp;


#endif /* SRC_FLUXRTC_FLUXPUSHH_H_ */
