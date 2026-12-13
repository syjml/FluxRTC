//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//

#ifndef INCLUDE_FLUX_CONFIG_H_
#define INCLUDE_FLUX_CONFIG_H_

#include "internal/flux_config_os.h"

#ifndef Flux_Enable_Datachannel
#define Flux_Enable_Datachannel 1
#endif
#ifndef Flux_Enable_Openh264
#define Flux_Enable_Openh264    1
#endif

#if Flux_OS_WIN
#ifndef Flux_Enable_Openssl
#define Flux_Enable_Openssl 0
#endif
#ifndef Flux_Enable_GPU_Encoding
#define Flux_Enable_GPU_Encoding 0
#endif
#ifndef Flux_Enable_Phtread
#define Flux_Enable_Phtread 0
#endif
#else
#ifndef Flux_Enable_Openssl
#define Flux_Enable_Openssl 0
#endif
#ifndef Flux_Enable_GPU_Encoding
#define Flux_Enable_GPU_Encoding 0
#endif
#ifndef Flux_Enable_Phtread
#define Flux_Enable_Phtread 1
#endif
#endif

#define Flux_StreamName_Lenght 128

#ifndef Flux_Enable_H265_Encoding
#define Flux_Enable_H265_Encoding 1
#endif
#ifndef Flux_Enable_MJpeg_Encoding
#define Flux_Enable_MJpeg_Encoding 0
#endif
#ifndef Flux_Enable_AV1_Encoding
#define Flux_Enable_AV1_Encoding 0
#endif

#ifndef Flux_Enable_RTC_Audio
#define Flux_Enable_RTC_Audio 1
#endif
#ifndef Flux_Enable_RTC_Video
#define Flux_Enable_RTC_Video 1
#endif

#ifndef Flux_Enable_Embbed
#define Flux_Enable_Embbed 0
#endif
#ifndef Flux_Enable_10bit
#define Flux_Enable_10bit 0
#endif

#ifndef Flux_Enable_Dtls
#define Flux_Enable_Dtls 1 //default:using dtls
#endif
#ifndef Flux_Enable_TWCC
#define Flux_Enable_TWCC 0
#endif

#ifndef Flux_Enable_H264Decoder
#define Flux_Enable_H264Decoder 0
#endif
#ifndef Flux_Enable_H264Decoder_So
#define Flux_Enable_H264Decoder_So 0
#endif

#if Flux_Enable_H264Decoder
#define Flux_Enable_Ffmpeg_Codec   0
#define Flux_Enable_FfmpegSo       1
#else
#ifndef Flux_Enable_Ffmpeg_Codec
#define Flux_Enable_Ffmpeg_Codec 1
#endif
#ifndef Flux_Enable_FfmpegSo
#define Flux_Enable_FfmpegSo 0
#endif
#endif

#if defined(__BYTE_ORDER) && defined(__BIG_ENDIAN) && (__BYTE_ORDER == __BIG_ENDIAN)
#define Flux_Little_Endian 0
#else
#define Flux_Little_Endian 1
#endif

#ifndef Flux_Enable_RtcpXr
#define Flux_Enable_RtcpXr 0
#endif
#define Flux_gatherTurn_WaitTime 3000 //ms

#endif /* INCLUDE_FLUX_CONFIG_H_ */
