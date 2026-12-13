//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#pragma once

#include <internal/util/fluxavinfo.h>

#include <cstdint>

namespace fluxrtc::meta {

void findStartCode(FluxVideoCodec codec, uint8_t* buf, int32_t bufLen,
                   int32_t* vpsPos, int32_t* vpsLen,
                   int32_t* spsPos, int32_t* spsLen,
                   int32_t* ppsPos, int32_t* ppsLen);
int32_t findPreStartCode(uint8_t* buf, int32_t bufLen);

int32_t createH264(FluxH2645Conf* conf, uint8_t* payload, int32_t nb);
int32_t createH265(FluxH2645Conf* conf, uint8_t* payload, int32_t nb);
int32_t parseH264(FluxH2645Meta* meta, uint8_t* payload, int32_t bufLen);
int32_t parseH265(FluxH2645Meta* meta, uint8_t* payload, int32_t bufLen);

int32_t parseH264Header(uint8_t* meta, int32_t nb, uint8_t* src, int32_t* hLen);
int32_t parseH265Header(uint8_t* meta, int32_t nb, uint8_t* src, int32_t* hLen);

int32_t getH264Sps(uint8_t* payload, int32_t nb, uint8_t** sps, int32_t* pspsLen);
int32_t getH265Sps(uint8_t* payload, int32_t nb, uint8_t** sps, int32_t* pspsLen);

void getH264Flv(FluxH2645Conf* conf, uint8_t* configBuf, int32_t* configLen);
void getH264FlvBySample(FluxSample* sps, FluxSample* pps, uint8_t* configBuf, int32_t* configLen);
void getH265Flv(FluxH2645Conf* conf, uint8_t* configBuf, int32_t* configLen);
void getH265FlvBySample(FluxSample* vps, FluxSample* sps, FluxSample* pps, uint8_t* configBuf, int32_t* configLen);

} // namespace fluxrtc::meta
