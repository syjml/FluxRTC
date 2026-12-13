//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#include <rtc/FluxDatachannel.h>

#include <internal/util/sys/FluxLog.h>
#include <ssl/FluxRtcDtls.h>
#include <util/sys/FluxSctp.h>

#if Flux_Enable_Datachannel

struct FluxDatachannelContext {
	FluxSctp sctp{};
	FluxRtcDtls* dtls = nullptr;
};

FluxDatachannel::FluxDatachannel(FluxRtcContext* ctx) {
	if (ctx == nullptr) {
		return;
	}
	context_ = std::make_unique<FluxDatachannelContext>();
	context_->dtls = ctx->dtls;

	context_->sctp.init(
	    [ctx](char* data, int32_t nb) {
		    if (data == nullptr || ctx->dtls == nullptr ||
		        ctx->dtls->session.state != FluxDtlsStateClientDone ||
		        ctx->dtls->session.isRecvAlert ||
		        ctx->state != Flux_Conn_State_Connected) {
			    return;
		    }
		    ctx->dtls->sendSctpData(reinterpret_cast<uint8_t*>(data), nb);
	    },
	    [ctx](uint16_t /*streamId*/, uint16_t /*ssn*/, uint32_t /*ppid*/, int /*flags*/,
	          uint8_t* data, size_t len) {
		    if (ctx->peerCallback == nullptr || !ctx->peerCallback->recvCallback.receiveMsg) {
			    return;
		    }
		    FluxFrame frame{};
		    frame.payload = data;
		    frame.nb = static_cast<int32_t>(len);
		    frame.uid = ctx->peerInfo->uid;
		    ctx->peerCallback->recvCallback.receiveMsg(&frame);
	    });
}

FluxDatachannel::~FluxDatachannel() = default;

void FluxDatachannel::onMessage(char* data, int32_t nb) {
	if (context_) {
		context_->sctp.receiveData(data, nb);
	}
}

void FluxDatachannel::sendMessage(FluxFrame* msgFrame) {
	if (context_) {
		context_->sctp.sendData(msgFrame);
	}
}

#endif
