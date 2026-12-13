//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//

#include <ice/FluxRtcSocket.h>
#include <rtc/FluxPush.h>
#include <internal/util/sys/FluxLog.h>
#include <internal/util/sys/FluxEndian.h>

void flux_push_audioPacket(FluxRtcContext *context, uint32_t audioSSrc,uint8_t* data){
	uint8_t marked=*(data+1);;
	uint8_t payloadtype=context->audioPayloadType;

	*(data+1)=payloadtype|marked;
	fluxrtc::endian::putBe32((char*)data+8,audioSSrc);
}

void flux_push_videoPacket(FluxRtcContext *context, uint32_t videoSSrc,uint8_t* data,uint32_t length){
	uint8_t marked=*(data+1);;
	uint8_t payloadtype=context->h264PayloadType;
#if Flux_Enable_TWCC
	uint16_t twccSeq;
#endif
	if (context->videoEncodeCodec == Flux_VED_H265)
		payloadtype=context->h265PayloadType;

	*(data+1)=payloadtype|marked;
	fluxrtc::endian::putBe32((char*)data+8,videoSSrc);

#if Flux_Enable_TWCC
	if(context->twcc){
		twccSeq=context->twccSeq++;//fluxrtc::endian::getBe16(tmp+17);
		fluxrtc::endian::putBe16((char*)data+17,twccSeq);
		flux_insert_twcc_local(context->twcc,twccSeq,length);
	}
#endif
}

int32_t flux_send_avpacket(FluxRtcSession *session, FluxRtpPacket *pkt,	fluxrtc::ByteBuffer *pbuf) {

	int32_t err = Flux_Ok;
	int32_t nn_encrypt = pbuf->pos();

#if Flux_Enable_Dtls
	if ((err = session->context.srtp->protectRtp(pbuf->data(), &nn_encrypt)) != Flux_Ok) {
		return fluxrtc::log::errorCode(err, "srtp protect");
	}
#endif

	return session->context.sock->write(pbuf->data(), nn_encrypt);
}

int32_t flux_send_avpacket2(FluxRtcContext *context, uint8_t* data,uint32_t length) {

	int32_t err = Flux_Ok;

	int32_t nn_encrypt = length;

	//if (session->push)	session->push->cache_nack(session->push->pubStream, pkt, pbuf->data(),nn_encrypt);
#if Flux_Enable_Dtls
	if ((err = context->srtp->protectRtp(data, &nn_encrypt)) != Flux_Ok) {
		return fluxrtc::log::errorCode(err, "srtp protect");
	}
#endif

	return context->sock->write((char*) data, nn_encrypt);
}

int32_t flux_send_nackpacket(FluxRtcContext *context, char *data, int32_t nb) {
	int32_t err = Flux_Ok;
	int32_t nn_encrypt = nb;
#if Flux_Enable_Dtls
	if ((err = context->srtp->protectRtp(data, &nn_encrypt)) != Flux_Ok) {
		return fluxrtc::log::errorCode(err, "srtp protect");
	}
#endif
	return context->sock->write(data, nn_encrypt);
}
