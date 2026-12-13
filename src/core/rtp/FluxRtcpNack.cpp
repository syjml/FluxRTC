//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#include <rtp/FluxRtcpNack.h>

#include <internal/util/fluxrtptype.h>
#include <internal/util/sys/FluxLog.h>
#include <internal/util/sys/FluxMath.h>

#include <cstdlib>
#include <cstring>
#include <vector>

void FluxRtcpNack::clear() {
	if (vsize == 0) {
		return;
	}
	if (nacks != nullptr) {
		std::memset(nacks, 0, vsize * sizeof(uint16_t));
	}
	vsize = 0;
}

void FluxRtcpNack::addSn(uint16_t sn) {
	if (vsize + 1 >= capacity) {
		const uint32_t newCap = capacity + 50;
		auto* tmp = static_cast<uint16_t*>(std::calloc(newCap, sizeof(uint16_t)));
		if (nacks != nullptr && vsize > 0) {
			std::memcpy(tmp, nacks, vsize * sizeof(uint16_t));
		}
		std::free(nacks);
		nacks = tmp;
		capacity = newCap;
	}
	fluxrtc::math::insertSortedUint16(nacks, sn, &vsize);
}

namespace fluxrtc::rtcp {

int32_t decodeNack(FluxRtcpCommon& comm, ByteBuffer& buffer) {
	comm.data = buffer.head();
	comm.nb_data = buffer.left();

	if (int32_t err = decodeHeader(comm, buffer); err != Flux_Ok) {
		return fluxrtc::log::errorCode(err, "decode header");
	}

	comm.nack->mediaSsrc = static_cast<uint32_t>(buffer.readBe32());

	for (int32_t i = 0; i < (comm.header.length - 2); ++i) {
		const uint16_t pid = static_cast<uint16_t>(buffer.readBe16());
		const uint16_t blp = static_cast<uint16_t>(buffer.readBe16());
		comm.nack->addSn(pid);

		for (int32_t j = 0; j < 16; ++j) {
			if ((blp & (1u << j)) != 0) {
				comm.nack->addSn(static_cast<uint16_t>(pid + j + 1));
			}
		}
	}

	return Flux_Ok;
}

int32_t encodeNack(FluxRtcpCommon& comm, ByteBuffer& buffer) {
	if (!buffer.require(static_cast<int32_t>(nackMaxBytes()))) {
		return fluxrtc::log::errorCode(ERROR_RTC_RTCP, "requires %llu bytes",
		                               static_cast<unsigned long long>(nackMaxBytes()));
	}

	std::vector<FluxPidBlp> chunks;
	chunks.reserve(comm.nack->vsize);

	FluxPidBlp chunk{};
	uint16_t pid = 0;
	for (uint32_t i = 0; i < comm.nack->vsize; ++i) {
		const uint16_t sn = comm.nack->nacks[i];
		if (!chunk.inUse) {
			chunk.pid = sn;
			chunk.blp = 0;
			chunk.inUse = true;
			pid = sn;
			continue;
		}
		const int32_t diff = static_cast<int32_t>(sn) - static_cast<int32_t>(pid);
		if (diff < 1) {
			fluxrtc::log::info("skip seq %d", sn);
		} else if (diff > 16) {
			chunks.push_back(chunk);
			chunk.pid = sn;
			chunk.blp = 0;
			chunk.inUse = true;
			pid = sn;
		} else {
			chunk.blp |= static_cast<uint16_t>(1u << (diff - 1));
		}
	}
	if (chunk.inUse) {
		chunks.push_back(chunk);
	}

	comm.header.length = static_cast<uint16_t>(2 + chunks.size());
	if (int32_t err = encodeHeader(comm, buffer); err != Flux_Ok) {
		return fluxrtc::log::errorCode(err, "encode header");
	}

	buffer.writeBe32(static_cast<int32_t>(comm.nack->mediaSsrc));
	for (const FluxPidBlp& c : chunks) {
		buffer.writeBe16(static_cast<int16_t>(c.pid));
		buffer.writeBe16(static_cast<int16_t>(c.blp));
	}

	return Flux_Ok;
}

void resetNackHeader(FluxRtcpCommon& comm, uint32_t ssrc) {
	comm.header.padding = 0;
	comm.header.type = FluxRtcpType_rtpfb;
	comm.header.rc = 1;
	comm.header.version = kRtcpVersion;
	comm.header.length = 0;
	comm.ssrc = ssrc;
	if (comm.nack != nullptr) {
		comm.nack->mediaSsrc = ssrc;
	}
}

void initNack(FluxRtcpCommon& comm, uint32_t ssrc) {
	if (comm.nack == nullptr) {
		comm.nack = new FluxRtcpNack{};
	}
	comm.nack->capacity = 50;
	if (comm.nack->nacks == nullptr) {
		comm.nack->nacks = static_cast<uint16_t*>(std::calloc(comm.nack->capacity, sizeof(uint16_t)));
	}
	resetNackHeader(comm, ssrc);
}

void destroyNack(FluxRtcpCommon& comm) noexcept {
	if (comm.nack == nullptr) {
		return;
	}
	std::free(comm.nack->nacks);
	comm.nack->nacks = nullptr;
	comm.nack->vsize = 0;
	delete comm.nack;
	comm.nack = nullptr;
}

} // namespace fluxrtc::rtcp
