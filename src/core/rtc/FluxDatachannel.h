//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//

#ifndef SRC_FLUXRTC_FLUXDATACHANNEL_H_
#define SRC_FLUXRTC_FLUXDATACHANNEL_H_

#include <internal/util/fluxtype.h>
#include <rtc/FluxRtcContext.h>

#if Flux_Enable_Datachannel

#include <cstdint>
#include <memory>

struct FluxDatachannelContext;

class FluxDatachannel {
public:
	explicit FluxDatachannel(FluxRtcContext* ctx);
	~FluxDatachannel();

	FluxDatachannel(const FluxDatachannel&) = delete;
	FluxDatachannel& operator=(const FluxDatachannel&) = delete;
	FluxDatachannel(FluxDatachannel&&) = delete;
	FluxDatachannel& operator=(FluxDatachannel&&) = delete;

	void onMessage(char* data, int32_t nb);
	void sendMessage(FluxFrame* msgFrame);

private:
	std::unique_ptr<FluxDatachannelContext> context_;
};

#endif
#endif /* SRC_FLUXRTC_FLUXDATACHANNEL_H_ */
