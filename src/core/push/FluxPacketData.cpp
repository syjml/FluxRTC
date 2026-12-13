//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#include <push/FluxPushDataSession.h>

#include <internal/util/sys/FluxLog.h>
#include <rtp/FluxRtpHeader.h>
#include <rtp/FluxRtpPacket.h>
#include <rtp/FluxRtpRawPayload.h>
#include <internal/util/fluxavinfo.h>
#include <internal/util/fluxrtptype.h>

#include <cstdlib>
#include <cstring>

struct FluxAudioSession {
	uint16_t audioSeq = 0;
	uint16_t twccSeq = 0;
	FluxPushDataSession* dataSession = nullptr;
	fluxrtc::ByteBuffer buf;
	FluxRtpPacket audioRawPacket{};
};

FluxAudioPacketizer::FluxAudioPacketizer(FluxPushDataSession* pushData) {
	if (pushData == nullptr) {
		return;
	}
	session_ = std::make_unique<FluxAudioSession>();
	session_->dataSession = pushData;
}

FluxAudioPacketizer::~FluxAudioPacketizer() {
	session_.reset();
}

void FluxAudioPacketizer::reset() {
	if (session_) {
		session_->audioSeq = 0;
	}
}

int32_t FluxAudioPacketizer::onAudio(FluxFrame* audioFrame) {
	if (!session_ || audioFrame == nullptr) {
		return 1;
	}

	FluxPacket* pkt = flux_pkt_getPutPacket(session_->dataSession->pushDataBuffer);
	session_->audioRawPacket.reset();

	session_->audioRawPacket.header.payload_type = 0;
	session_->audioRawPacket.header.ssrc = 0;
	session_->audioRawPacket.frame_type = FluxFrameTypeAudio;
	session_->audioRawPacket.header.marker = fluxtrue;
	session_->audioRawPacket.header.sequence = session_->audioSeq++;
	session_->audioRawPacket.header.timestamp = static_cast<uint32_t>(audioFrame->pts);
	session_->audioRawPacket.header.padding_length = 0;
	session_->audioRawPacket.payload_type = FluxRtpPacketPayloadTypeRaw;

	session_->buf.reset(reinterpret_cast<char*>(pkt->payload), pkt->capacity);

	int32_t err = session_->audioRawPacket.header.encode(session_->buf);
	if (err != Flux_Ok) {
		return fluxrtc::log::errorCode(err, "audio rtp header(%d) encode packet fail",
		                               session_->audioRawPacket.payload_type);
	}

	session_->buf.writeBytes(reinterpret_cast<char*>(audioFrame->payload), audioFrame->nb);

	if (session_->audioRawPacket.header.padding_length > 0) {
		const uint8_t padding = session_->audioRawPacket.header.padding_length;
		if (!session_->buf.require(padding)) {
			return fluxrtc::log::errorCode(ERROR_RTC_RTP_MUXER, "padding requires %d bytes", padding);
		}
		std::memset(session_->buf.head(), padding, padding);
		session_->buf.skip(padding);
	}
	pkt->length = session_->buf.pos();
	pkt->sequence = session_->audioRawPacket.header.sequence;

	return err;
}

int32_t flux_create_pushData(FluxPushData* pushData, FluxPacketBuffer* pushDataBuffer) {
	if (pushData == nullptr || pushDataBuffer == nullptr) {
		return 1;
	}

	auto* session = new FluxPushDataSession();
	session->pushDataBuffer = pushDataBuffer;
	session->buffer = static_cast<uint8_t*>(std::malloc(kRtpPacketSize));
	pushData->pushData = session;
	return Flux_Ok;
}

void flux_destroy_pushData(FluxPushData* pushData) {
	if (pushData == nullptr || pushData->pushData == nullptr) {
		return;
	}
	auto* session = static_cast<FluxPushDataSession*>(pushData->pushData);
	std::free(session->buffer);
	session->buffer = nullptr;
	delete session;
	pushData->pushData = nullptr;
}
