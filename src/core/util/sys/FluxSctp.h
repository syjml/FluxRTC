//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#pragma once

#include <internal/util/fluxavinfo.h>
#include <internal/util/fluxtype.h>

#if Flux_Enable_Datachannel
#include <usrsctp.h>

#include <cstddef>
#include <cstdint>
#include <functional>

inline constexpr int32_t kFluxSctpMtu = 1188;
inline constexpr uint16_t kFluxSctpDefaultPort = 5000;

class FluxSctp {
public:
	using SendDtlsCallback = std::function<void(char* data, int32_t nb)>;
	using ReceiveMsgCallback = std::function<void(uint16_t streamId, uint16_t ssn, uint32_t ppid,
	                                              int flags, uint8_t* data, size_t len)>;

	FluxSctp() = default;
	~FluxSctp();

	FluxSctp(const FluxSctp&) = delete;
	FluxSctp& operator=(const FluxSctp&) = delete;
	FluxSctp(FluxSctp&&) = delete;
	FluxSctp& operator=(FluxSctp&&) = delete;

	void init(SendDtlsCallback onSendDtls, ReceiveMsgCallback onReceiveMsg);
	void destroy() noexcept;

	void sendData(FluxFrame* msgFrame);
	void receiveData(char* data, int32_t nb);

	uint16_t streamId = 0;
	uint16_t maxPacketLifeTime = 0;
	uint16_t maxRetransmits = 0;
	uint16_t ordered = 1;
	struct sctp_sendv_spa spa{};
	struct socket* localSock = nullptr;
	SendDtlsCallback onSendDtlsMsg{};
	ReceiveMsgCallback onReceiveMsg{};

private:
	bool initialized_ = false;
};

#endif
