//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//

#ifndef INCLUDE_FLUXUTIL_BUFFER2_FLUXPACKET_H_
#define INCLUDE_FLUXUTIL_BUFFER2_FLUXPACKET_H_
#include <internal/util/fluxtype.h>
#include <internal/util/fluxavinfo.h>

typedef struct{
	uint16_t putIndex;
	uint16_t getIndex;
	int16_t  vsize;
	uint16_t capacity;
	FluxPacket* packetData;
}FluxPacketBuffer;

FluxPacket* flux_pkt_getPacket(FluxPacketBuffer* dataBuffer);
FluxPacket* flux_pkt_getPutPacket(FluxPacketBuffer* dataBuffer);
FluxPacket* flux_pkt_getPacketBySeq(FluxPacketBuffer* dataBuffer,uint16_t seq);
int32_t flux_pkt_checkBuffer(FluxPacketBuffer* dataBuffer,uint32_t capacity);

FluxPacketBuffer* flux_create_packetBuffer(int32_t rtpCount,int32_t payloadSize);
void flux_destroy_packetBuffer(FluxPacketBuffer* pushDataBuffer);

#endif /* INCLUDE_FLUXUTIL_BUFFER2_FLUXPACKET_H_ */
