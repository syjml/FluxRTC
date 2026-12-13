//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//

#include <internal/util/buffer/FluxPacket.h>


FluxPacket* flux_pkt_getPacket(FluxPacketBuffer* dataBuffer){
	FluxPacket* data=NULL;
	if(dataBuffer==NULL || dataBuffer->vsize < 1)
		return NULL;

	data = &dataBuffer->packetData[dataBuffer->getIndex++];

	if(dataBuffer->getIndex>=dataBuffer->capacity)
		dataBuffer->getIndex=0;

	dataBuffer->vsize--;
	return data;
}

FluxPacket* flux_pkt_getPutPacket(FluxPacketBuffer* dataBuffer){
	FluxPacket* data=NULL;
	if(dataBuffer==NULL)
		return NULL;

	data = &dataBuffer->packetData[dataBuffer->putIndex++];

	if(dataBuffer->putIndex>=dataBuffer->capacity)
		dataBuffer->putIndex=0;

	dataBuffer->vsize++;
	return data;
}


FluxPacket* flux_pkt_getPacketBySeq(FluxPacketBuffer* dataSession,uint16_t sid){
	int32_t i;
	if(dataSession==NULL)
		return NULL;

	for(i=0;i<dataSession->capacity;i++){
		if(dataSession->packetData[i].sequence==sid)
			return &dataSession->packetData[i];
	}

	return NULL;
}

static int32_t flux_resetPacketSize(FluxPacketBuffer* dataSession,uint32_t capacity){
	int32_t i;
	uint32_t minus=0;
	uint32_t preCapacity=0;
	FluxPacket* pkts=NULL;
	uint32_t payloadSize=0;
	if(dataSession==NULL)
		return 1;

	if(capacity<=dataSession->capacity)
		return Flux_Ok;

	payloadSize=dataSession->packetData[0].capacity;
	preCapacity=dataSession->capacity;
	minus=capacity-preCapacity;

	pkts=(FluxPacket*)std::malloc(sizeof(FluxPacket)*capacity);

	std::memcpy((char*)pkts,(char*)dataSession->packetData,preCapacity*sizeof(FluxPacket));

	for(i=0;i<minus;i++){
		pkts[preCapacity+i].sequence=0;
		pkts[preCapacity+i].length=0;
		pkts[preCapacity+i].capacity=payloadSize;
		pkts[preCapacity+i].payload=(uint8_t*)std::malloc(payloadSize);
	}

	dataSession->capacity=capacity;
	std::free(dataSession->packetData);
	dataSession->packetData = nullptr;
	dataSession->packetData=pkts;
	return Flux_Ok;
}

int32_t flux_pkt_checkBuffer(FluxPacketBuffer* dataSession,uint32_t capacity){
	if(capacity<=dataSession->capacity)
		return Flux_Ok;

	return flux_resetPacketSize(dataSession,capacity);
}

FluxPacketBuffer* flux_create_packetBuffer(int32_t rtpCount,int32_t payloadSize){
	int32_t i;
	FluxPacketBuffer* packetBuffer=(FluxPacketBuffer*)std::calloc(sizeof(FluxPacketBuffer),1);
	packetBuffer->capacity=rtpCount;
	packetBuffer->putIndex=0;
	packetBuffer->getIndex=0;
	packetBuffer->packetData=(FluxPacket*)std::calloc(sizeof(FluxPacket),rtpCount);
	for(i=0;i<rtpCount;i++){
		packetBuffer->packetData[i].sequence=0;
		packetBuffer->packetData[i].length=0;
		packetBuffer->packetData[i].capacity=payloadSize;
		packetBuffer->packetData[i].payload=(uint8_t*)std::malloc(payloadSize);
	}
	return packetBuffer;
}

void flux_destroy_packetBuffer(FluxPacketBuffer* packetBuffer){
	int32_t i;

	if(packetBuffer==NULL)
		return;

	if(packetBuffer->packetData){
		for(i=0;i<packetBuffer->capacity;i++){
			std::free(packetBuffer->packetData[i].payload);
			packetBuffer->packetData[i].payload = nullptr;
		}
	}
	std::free(packetBuffer->packetData);
	packetBuffer->packetData = nullptr;

}

