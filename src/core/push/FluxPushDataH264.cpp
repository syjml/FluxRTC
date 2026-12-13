//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#include <rtp/FluxRtpHeader.h>
#include <rtp/FluxRtpPacket.h>

#include <rtp/FluxRtpRawPayload.h>
#include <rtp/FluxRtpSTAPPayload.h>
#include <rtp/FluxRtpFUAPayload.h>

#include <internal/util/sys/FluxLog.h>
#include <internal/video/FluxMeta.h>
#include <push/FluxPushDataSession.h>

typedef struct{
	uint16_t videoSeq;
	uint16_t twccSeq;

	FluxPushDataSession *dataBuffer;

	char* videoBuf;

	FluxFuaH264Data videoFua2Data;
	FluxRtpRawData videoRawData;
	FluxRtpSTAPData stapData;

	fluxrtc::ByteBuffer buf;

	FluxRtpPacket videoFuaPacket;
	FluxRtpPacket videoRawPacket;
	FluxRtpPacket videoStapPacket;
}FluxPushVideoSession;


static int32_t flux_encodeVideo(FluxPushVideoSession *session,
		FluxRtpPacket *pkt,FluxPacket* pktData) {
	uint8_t padding;
	int32_t err = 0;

	session->buf.reset((char*) pktData->payload, pktData->capacity);

	if ((err = pkt->header.encode(session->buf)) != Flux_Ok) {
		return fluxrtc::log::errorCode(err, "h264 rtp header(%d) encode packet fail",
				pkt->payload_type);
	}

	if (pkt->payload_type == FluxRtpPacketPayloadTypeRaw) {
		err = session->videoRawData.encode(session->buf);
	} else if (pkt->payload_type == FluxRtpPacketPayloadTypeFUA2) {
		err = session->videoFua2Data.encode(session->buf);
	} else if (pkt->payload_type == FluxRtpPacketPayloadTypeSTAP) {
		err = session->stapData.encodeH264(session->buf);
		session->stapData.reset();
	}

	if (err != Flux_Ok) {
		return fluxrtc::log::errorCode(err, "h264 rtp payload(%d) encode packet fail",
				pkt->payload_type);
	}

	if (pkt->header.padding_length > 0) {
		padding = pkt->header.padding_length;
		if (!session->buf.require(padding)) {
			return fluxrtc::log::errorCode(ERROR_RTC_RTP_MUXER,
					"padding requires %d bytes", padding);
		}
		std::memset(session->buf.head(), padding, padding);
		session->buf.skip(padding);
	}

	pktData->length=session->buf.pos();
	pktData->sequence=pkt->header.sequence;

	return Flux_Ok;
}

static int32_t flux_push_h264_package_stap_a(
		void* psession,FluxH2645Conf *conf,uint64_t timestamp) {
	int32_t err = Flux_Ok;
	FluxPushVideoSession *session=(FluxPushVideoSession*)psession;
	FluxSample sps_sample;
	FluxSample pps_sample;
	FluxPacket* pktData=NULL;
	if(psession==NULL || conf==NULL || conf->spsLen<=0 || conf->ppsLen<=0) return 1;
	flux_pkt_checkBuffer(session->dataBuffer->pushDataBuffer,session->dataBuffer->pushDataBuffer->vsize+1);
	pktData=flux_pkt_getPutPacket(session->dataBuffer->pushDataBuffer);

	session->videoStapPacket.reset();
	session->videoStapPacket.header.payload_type = 0;
	session->videoStapPacket.header.ssrc =0;
	session->videoStapPacket.frame_type = FluxFrameTypeVideo;
	session->videoStapPacket.nalu_type = (FluxAvcNaluType) kStapA;
	session->videoStapPacket.header.marker = fluxfalse;
	session->videoStapPacket.header.sequence = session->videoSeq++;
	session->videoStapPacket.header.timestamp = timestamp;

	session->videoStapPacket.payload_type = FluxRtpPacketPayloadTypeSTAP;

	session->stapData.reset();

	sps_sample.nb=conf->spsLen;
	sps_sample.bytes=(char*)conf->sps;

	pps_sample.nb=conf->ppsLen;
	pps_sample.bytes=(char*)conf->pps;


	session->stapData.nri = (FluxAvcNaluType) ((uint8_t) sps_sample.bytes[0]);

	session->stapData.nalus.push(sps_sample);
	session->stapData.nalus.push(pps_sample);

	if ((err = flux_encodeVideo(session, &session->videoStapPacket,pktData))
			!= Flux_Ok) {
		return fluxrtc::log::errorCode(err, "encode packet");
	}

	return err;
}

static int32_t flux_push_h264_package_single_nalu2(FluxPushVideoSession *session,FluxFrame *videoFrame,fluxbool isLast) {
	int32_t err = Flux_Ok;
	FluxPacket* pktData;

	flux_pkt_checkBuffer(session->dataBuffer->pushDataBuffer,session->dataBuffer->pushDataBuffer->vsize+1);
	pktData=flux_pkt_getPutPacket(session->dataBuffer->pushDataBuffer);

	session->videoRawPacket.reset();
	session->videoRawPacket.header.payload_type = 0;
	session->videoRawPacket.header.ssrc = 0;
	session->videoRawPacket.frame_type = FluxFrameTypeVideo;
	session->videoRawPacket.header.sequence = session->videoSeq++;
	session->videoRawPacket.header.timestamp = videoFrame->pts;
	session->videoRawPacket.header.marker = isLast ? fluxtrue : fluxfalse;
	session->videoRawPacket.payload_type = FluxRtpPacketPayloadTypeRaw;

	session->videoRawData.payload = session->videoBuf;
	session->videoRawData.nb = videoFrame->nb;
	std::memcpy(session->videoRawData.payload, videoFrame->payload,
			session->videoRawData.nb);

	if ((err = flux_encodeVideo( session, &session->videoRawPacket,pktData))
			!= Flux_Ok) {
		return fluxrtc::log::errorCode(err, "encode packet");
	}

	return err;
}

static int32_t flux_push_h264_package_fu_a(FluxPushVideoSession *session,
		FluxFrame *videoFrame, int32_t fu_payload_size, fluxbool isLast) {
	int32_t err = Flux_Ok;
	int32_t plen = videoFrame->nb;
	int32_t packet_size;
	uint8_t *pdata = videoFrame->payload;
	char *payload = (char*) pdata + 1;
	int32_t nb_left = plen - 1;
	uint8_t header = pdata[0];
	uint8_t nal_type = header & kNalTypeMask;

	FluxPacket* pktData=NULL;
	uint32_t num_of_packet;

	if (nb_left <= 0) return 1;
	num_of_packet = 1 + (nb_left-1) / fu_payload_size;

	flux_pkt_checkBuffer(session->dataBuffer->pushDataBuffer,session->dataBuffer->pushDataBuffer->vsize+num_of_packet);

	for (uint32_t i = 0; i < num_of_packet; ++i) {
		packet_size = flux_min(nb_left, fu_payload_size);

		session->videoFuaPacket.reset();
		session->videoFuaPacket.header.payload_type = 0;
		session->videoFuaPacket.header.ssrc = 0;
		session->videoFuaPacket.frame_type = FluxFrameTypeVideo;
		session->videoFuaPacket.header.sequence = session->videoSeq++;
		session->videoFuaPacket.header.timestamp = videoFrame->pts;
		session->videoFuaPacket.header.marker = (isLast && i == num_of_packet - 1) ? 1 : 0;

		session->videoFuaPacket.payload_type = FluxRtpPacketPayloadTypeFUA2;

		std::memset(&session->videoFua2Data, 0, sizeof(FluxFuaH264Data));
		session->videoFua2Data.nri = (FluxAvcNaluType) header;
		session->videoFua2Data.nalu_type = (FluxAvcNaluType) nal_type;
		session->videoFua2Data.start = (i == 0) ? 1 : 0;
		session->videoFua2Data.end = (i == (num_of_packet - 1)) ? 1 : 0;

		session->videoFua2Data.payload = session->videoBuf;
		session->videoFua2Data.nb = packet_size;
		std::memcpy(session->videoFua2Data.payload, payload, packet_size);

		payload += packet_size;
		nb_left -= packet_size;

		pktData=flux_pkt_getPutPacket(session->dataBuffer->pushDataBuffer);

		if ((err = flux_encodeVideo(session, &session->videoFuaPacket,pktData))
				!= Flux_Ok) {
			return fluxrtc::log::errorCode(err, "encode packet");
		}
	}

	return err;
}


static int32_t flux_push_h264_video(void *psession,
		FluxFrame *videoFrame, fluxbool isLast) {
	int32_t err = Flux_Ok;
	FluxPushVideoSession *session=(FluxPushVideoSession*)psession;
	if (session == NULL || videoFrame == NULL || videoFrame->payload == NULL || videoFrame->nb <= 0)
		return 1;
	if (videoFrame->nb <= kRtpMaxPayloadSize) {
		if ((err = flux_push_h264_package_single_nalu2(session,videoFrame,isLast))
				!= Flux_Ok) {
			return fluxrtc::log::errorCode(err, "package single nalu");
		}

	} else {
		if ((err = flux_push_h264_package_fu_a(session, videoFrame,
				kRtpMaxPayloadSize, isLast)) != Flux_Ok) {
			return fluxrtc::log::errorCode(err, "package fu-a");
		}
	}

	return err;
}

namespace {

class H264VideoPacketizer final : public FluxVideoPacketizer {
public:
	explicit H264VideoPacketizer(FluxPushDataSession* pushData) {
		session_.dataBuffer = pushData;
		session_.videoSeq = 0;
		session_.videoBuf = static_cast<char*>(std::calloc(kRtpPacketSize, 1));
		session_.stapData.init();
	}

	~H264VideoPacketizer() override {
		std::free(session_.videoBuf);
		session_.videoBuf = nullptr;
	}

	void reset() override {
		session_.videoSeq = 0;
	}

	int32_t onVideo(FluxFrame* videoFrame, fluxbool isLast) override {
		return flux_push_h264_video(&session_, videoFrame, isLast);
	}

	int32_t onMeta(FluxH2645Conf* conf, uint64_t timestamp) override {
		return flux_push_h264_package_stap_a(&session_, conf, timestamp);
	}

private:
	FluxPushVideoSession session_{};
};

} // namespace

std::unique_ptr<FluxVideoPacketizer> createH264VideoPacketizer(FluxPushDataSession* pushData) {
	if (pushData == nullptr) {
		return nullptr;
	}
	return std::make_unique<H264VideoPacketizer>(pushData);
}

