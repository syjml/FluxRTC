//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//

#include <ice/FluxRtcSocket.h>

#include <rtc/FluxRtcRtcp.h>
#include <rtc/FluxRtcSession.h>

#include <internal/util/sys/FluxLog.h>
#include <internal/util/sys/FluxSRtp.h>

#include <internal/util/fluxrtptype.h>
#include <internal/stream/FluxStreamType.h>

int32_t flux_send_rtcppacket(FluxRtcContext *context, char *data, int32_t nb) {
	int32_t err = Flux_Ok;
	int32_t nn_encrypt = nb;

#if Flux_Enable_Dtls
	if ((err = context->srtp->protectRtcp(data, &nn_encrypt)) != Flux_Ok) {
		return fluxrtc::log::errorCode(err, "srtp protect");
	}
#endif

	return context->sock->write(data, nn_encrypt);
}


void flux_do_request_keyframe(FluxRtcContext *context, uint32_t ssrc) {

	if (context && context->peerCallback && context->peerCallback->rtcCallback.sendRequest)
		context->peerCallback->rtcCallback.sendRequest(context->peerInfo->uid, ssrc,
				Flux_Req_Sendkeyframe);

}

int32_t flux_send_rtcp_fb_pli(FluxRtcContext *context, uint32_t ssrc) {

	char buf[kRtpPacketSize];
	fluxrtc::ByteBuffer stream;
	stream.reset(buf, sizeof(buf));
	stream.writeU8(0x81);
	stream.writeU8(kPsFb);
	stream.writeBe16(2);
	stream.writeBe32(ssrc);
	stream.writeBe32(ssrc);
	return flux_send_rtcppacket(context,stream.data(),stream.pos());
}


int32_t flux_send_rtcp_fb_twcc(FluxRtcContext *context, FluxRecvTWCC* twcc,int32_t twcc_fb_count) {
	int32_t err = Flux_Ok;
	char pkt[kRtpPacketSize];
	fluxrtc::ByteBuffer stream ;
	stream.reset(pkt, sizeof(pkt));
	if ((err = twcc->encode(stream)) != Flux_Ok) {
		return fluxrtc::log::errorCode(err, "encode, count=%u",twcc_fb_count);
	}

	return flux_send_rtcppacket(context,stream.data(),stream.pos());

}

int32_t flux_send_rtcp_sr(FluxRtcContext *context, fluxbool isAudio,uint32_t ssrc) {
	uint32_t ts;
	uint64_t stamp,ntp;
	FluxSendStats* stats=&context->stats.sendStats;
	char buf[kRtpPacketSize];
	fluxrtc::ByteBuffer stream;

	if(isAudio&&stats->audioStartTime==0)
		return Flux_Ok;

	if(!isAudio&&stats->videoStartTime==0)
		return Flux_Ok;

	stamp = fluxrtc::time::uptimeMicros() - (isAudio?stats->audioStartTime:stats->videoStartTime);

	ntp = fluxrtc::time::NtpTimestamp::millisToNtp(stamp / 1000);
	ts=stamp*(isAudio?context->peerInfo->pushAudio.sample:90000)/FLUX_UTIME_SECONDS;


	stream.reset(buf, sizeof(buf));
	stream.writeU8(0x80);
	stream.writeU8(kSR);
	stream.writeBe16(6);
	stream.writeBe32(ssrc);

	stream.writeBe64(ntp);
	stream.writeBe32(ts);
	stream.writeBe32(isAudio?stats->audioRtpPacketCount:stats->videoRtpPacketCount);
	stream.writeBe32(isAudio?stats->audioRtpBytes:stats->videoRtpBytes);

	return flux_send_rtcppacket(context,stream.data(),stream.pos());
}



int32_t flux_send_rtcp_rr(FluxRtcContext *context,fluxbool isAudio, uint32_t ssrc,
		FluxReceiveNackBuffer *rtp_queue, const uint64_t last_send_systime,
		fluxrtc::time::NtpTimestamp *last_send_ntp) {

	// @see https://tools.ietf.org/html/rfc3550#section-6.4.2
	uint8_t fraction_lost = 0;
	uint32_t interarrival_jitter;
	uint32_t rr_lsr,rr_dlsr,dlsr;

	uint32_t cumulative_number_of_packets_lost = 0 & 0x7FFFFF;
	uint32_t extended_highest_sequence =
			rtp_queue->extendedHighestSequence();
	fluxrtc::ByteBuffer stream;
	char buf[kRtpPacketSize];
	stream.reset(buf, sizeof(buf));
	stream.writeU8(0x81);
	stream.writeU8(kRR);
	stream.writeBe16(7);
	stream.writeBe32(ssrc);


	if(!isAudio){
		fraction_lost=context->stats.getFractionLost(&context->stats.recvStats.video);
		cumulative_number_of_packets_lost=context->stats.getLostCount(&context->stats.recvStats.video) & 0x7FFFFF;
	}

	interarrival_jitter = 0;

	 rr_lsr = 0;
	 rr_dlsr = 0;

	if (last_send_systime > 0) {
		rr_lsr = last_send_ntp->compact32();
		dlsr = static_cast<uint32_t>((fluxrtc::time::uptimeMicros() - last_send_systime) / 1000);
		rr_dlsr = ((dlsr / 1000) << 16) | ((dlsr % 1000) * 65536 / 1000);
	}

	stream.writeBe32(ssrc);
	stream.writeU8(fraction_lost);
	stream.writeBe24(cumulative_number_of_packets_lost);
	stream.writeBe32(extended_highest_sequence);
	stream.writeBe32(interarrival_jitter);
	stream.writeBe32(rr_lsr);
	stream.writeBe32(rr_dlsr);

	return flux_send_rtcppacket(context,stream.data(),stream.pos());
}

int32_t flux_send_rtcp_xr_rrtr(FluxRtcContext *context, uint32_t ssrc) {


	/*
	 @see: http://www.rfc-editor.org/rfc/rfc3611.html#section-2

	 0                   1                   2                   3
	 0 1 2 3 4 5 6 7 8 9 0 1 2 3 4 5 6 7 8 9 0 1 2 3 4 5 6 7 8 9 0 1
	 +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
	 |V=2|P|reserved |   PT=XR=207   |             length            |
	 +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
	 |                              SSRC                             |
	 +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
	 :                         report blocks                         :
	 +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+

	 @see: http://www.rfc-editor.org/rfc/rfc3611.html#section-4.4

	 0                   1                   2                   3
	 0 1 2 3 4 5 6 7 8 9 0 1 2 3 4 5 6 7 8 9 0 1 2 3 4 5 6 7 8 9 0 1
	 +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
	 |     BT=4      |   reserved    |       block length = 2        |
	 +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
	 |              NTP timestamp, most significant word             |
	 +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
	 |             NTP timestamp, least significant word             |
	 +-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+-+
	 */
	const uint64_t now = fluxrtc::time::uptimeMicros();
	char buf[kRtpPacketSize];
	fluxrtc::ByteBuffer stream;
	const auto cur_ntp = fluxrtc::time::NtpTimestamp::fromMillis(now / 1000);

	stream.reset(buf, sizeof(buf));
	stream.writeU8(0x80);
	stream.writeU8(kXR);
	stream.writeBe16(4);
	stream.writeBe32(ssrc);
	stream.writeU8(4);
	stream.writeU8(0);
	stream.writeBe16(2);
	stream.writeBe32(cur_ntp.seconds);
	stream.writeBe32(cur_ntp.fractions);

	return flux_send_rtcppacket(context,stream.data(),stream.pos());
}

int32_t flux_check_send_nacks(FluxRtcContext *context, FluxRtpRecvNack *nack,
		uint32_t ssrc, uint32_t *sent_nacks, uint32_t *timeout_nacks) {

	int32_t err=Flux_Ok;
	int32_t nb_protected_buf;
	char buf[kRtcpPacketSize];
	fluxrtc::ByteBuffer stream;

    nack->initRtcpNack(ssrc);
	nack->rtcp.nack->clear();

	nack->collectNackSeqs(nack->rtcp.nack, *timeout_nacks);

	if (nack->rtcp.nack->vsize == 0)
		return Flux_Ok;


	stream.reset(buf, sizeof(buf));

	fluxrtc::rtcp::resetNackHeader(nack->rtcp, ssrc);

	fluxrtc::rtcp::encodeNack(nack->rtcp, stream);
	nb_protected_buf = stream.pos();

#if Flux_Enable_Dtls
	if ((err = context->srtp->protectRtcp(stream.data(), &nb_protected_buf)) != Flux_Ok) {
		nack->rtcp.nack->clear();
		return fluxrtc::log::errorCode(err, "check send nacks");
	}
#endif

	context->sock->write(stream.data(), nb_protected_buf);
	nack->rtcp.nack->clear();

	return Flux_Ok;
}


