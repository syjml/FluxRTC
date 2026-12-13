//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#ifndef FLUXWEBRTC_FLUXRTCCOMM_H_
#define FLUXWEBRTC_FLUXRTCCOMM_H_

#include <internal/util/fluxtype.h>

#define FLUX_UTIME_MILLISECONDS 1000

#ifdef __cplusplus
inline constexpr int32_t kRtpPacketSize        = 1500;

inline constexpr uint8_t kSR   = 200;
inline constexpr uint8_t kRR   = 201;
inline constexpr uint8_t kSDES = 202;
inline constexpr uint8_t kBye  = 203;
inline constexpr uint8_t kApp  = 204;

// @see: https://tools.ietf.org/html/rfc4585#section-6.1
inline constexpr uint8_t kRtpFb = 205;
inline constexpr uint8_t kPsFb  = 206;
inline constexpr uint8_t kXR    = 207;

// Firefox defaults as 109, Chrome is 111.
inline constexpr int32_t kAudioPayloadType     = 111;
inline constexpr int32_t kAudioChannel         = 2;
inline constexpr int32_t kAudioSamplerate      = 48000;

// Firefox defaults as 126, Chrome is 102.
inline constexpr int32_t kVideoPayloadType = 102;
inline constexpr int32_t kVideoSamplerate  = 90000;
inline constexpr int32_t kRtpMaxPayloadSize = kRtpPacketSize - 200;

inline constexpr int32_t kRtcpPacketSize = 1500;
inline constexpr uint8_t kRtcpVersion = 0x2;

// 1500 - 20(ip_header) - 8(udp_header)
inline constexpr int32_t kMaxUDPDataSize = 1472;

// @see: https://tools.ietf.org/html/rfc4585#section-6.3
inline constexpr uint8_t kPLI  = 1;
inline constexpr uint8_t kSLI  = 2;
inline constexpr uint8_t kRPSI = 3;
inline constexpr uint8_t kFIR  = 4;
inline constexpr uint8_t kAFB  = 15;

inline constexpr int32_t kRtpHeaderFixedSize   = 12;
inline constexpr uint8_t kRtpMarker        = 0x80;

// @see: https://tools.ietf.org/html/rfc6184#section-5.2
inline constexpr uint8_t kStapA            = 24;
inline constexpr uint8_t kFuA              = 28;

// @see: https://tools.ietf.org/html/rfc6184#section-5.8
inline constexpr uint8_t kStart            = 0x80; // Fu-header start bit
inline constexpr uint8_t kEnd              = 0x40; // Fu-header end bit
#else
#define  kRtpPacketSize         1500
#define  kRtcpPacketSize   		1500
#define  kRtpMaxPayloadSize     1300
#define  kMaxUDPDataSize        1472
#define  kAudioPayloadType      111
#define  kVideoPayloadType      102
#define  kStapA   0x18
#define  kFuA     0x1c
#define  kStart             0x80 // Fu-header start bit
#define  kEnd               0x40 // Fu-header end bit
#define  kPLI   0x01
#define  kSLI   0x02
#define  kRPSI  0x03
#define  kFIR   0x04
#define  kAFB   0x0F
#define  kRtcpVersion  0x2
#define  kSR   (uint8_t)200
#define  kRR    (uint8_t)201
#define  kXR     (uint8_t)207
#define kPsFb   (uint8_t)206
#define kRtpMarker 0x80

#endif
#endif /* FLUXWEBRTC_FLUXRTCCOMM_H_ */
