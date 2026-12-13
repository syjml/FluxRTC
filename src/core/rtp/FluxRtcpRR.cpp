//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#include <rtp/FluxRtcpRR.h>

#include <internal/util/fluxrtptype.h>
#include <internal/util/sys/FluxLog.h>

namespace fluxrtc::rtcp {

void initRR(FluxRtcpCommon& comm) {
	comm.header.padding = 0;
	comm.header.type = FluxRtcpType_rr;
	comm.header.rc = 0;
	comm.header.version = kRtcpVersion;
	comm.header.length = 7;
	comm.ssrc = 0;
	if (comm.rb == nullptr) {
		comm.rb = new FluxRtcpRB{};
	}
}

void destroyRR(FluxRtcpCommon& comm) noexcept {
	delete comm.rb;
	comm.rb = nullptr;
}

int32_t decodeRR(FluxRtcpCommon& comm, ByteBuffer& buffer) {
	if (comm.rb == nullptr) {
		return fluxrtc::log::errorCode(1, "RtcpRB is null");
	}

	comm.data = buffer.head();
	comm.nb_data = buffer.left();

	if (int32_t err = decodeHeader(comm, buffer); err != Flux_Ok) {
		return fluxrtc::log::errorCode(err, "decode header");
	}

	if (comm.header.rc == 0) {
		return ERROR_RTC_RTCP_EMPTY_RR;
	}

	comm.rb->ssrc = static_cast<uint32_t>(buffer.readBe32());
	comm.rb->fraction_lost = buffer.readU8();
	comm.rb->lost_packets = static_cast<uint32_t>(buffer.readBe24());
	comm.rb->highest_sn = static_cast<uint32_t>(buffer.readBe32());
	comm.rb->jitter = static_cast<uint32_t>(buffer.readBe32());
	comm.rb->lsr = static_cast<uint32_t>(buffer.readBe32());
	comm.rb->dlsr = static_cast<uint32_t>(buffer.readBe32());

	if (comm.header.rc > 1) {
		char buf[1500];
		buffer.readBytes(buf, (comm.header.rc - 1) * 24);
	}

	return Flux_Ok;
}

int32_t encodeRR(FluxRtcpCommon& comm, ByteBuffer& buffer) {
	if (comm.rb == nullptr) {
		return fluxrtc::log::errorCode(1, "RtcpRB is null");
	}

	if (!buffer.require(static_cast<int32_t>(rrBytes(comm)))) {
		return fluxrtc::log::errorCode(ERROR_RTC_RTCP, "requires %llu bytes",
		                               static_cast<unsigned long long>(rrBytes(comm)));
	}

	comm.header.rc = 1;
	if (int32_t err = encodeHeader(comm, buffer); err != Flux_Ok) {
		return fluxrtc::log::errorCode(err, "encode header");
	}

	buffer.writeBe32(static_cast<int32_t>(comm.rb->ssrc));
	buffer.writeU8(comm.rb->fraction_lost);
	buffer.writeBe24(static_cast<int32_t>(comm.rb->lost_packets));
	buffer.writeBe32(static_cast<int32_t>(comm.rb->highest_sn));
	buffer.writeBe32(static_cast<int32_t>(comm.rb->jitter));
	buffer.writeBe32(static_cast<int32_t>(comm.rb->lsr));
	buffer.writeBe32(static_cast<int32_t>(comm.rb->dlsr));

	return Flux_Ok;
}

uint64_t rrBytes(const FluxRtcpCommon& comm) noexcept {
	return static_cast<uint64_t>((comm.header.length + 1) * 4);
}

void setRRSenderNtp(FluxRtcpCommon& comm, uint64_t ntp) {
	if (comm.rb == nullptr) {
		return;
	}
	comm.rb->lsr = static_cast<uint32_t>((ntp >> 16) & 0x00000000FFFFFFFFULL);
}

} // namespace fluxrtc::rtcp
