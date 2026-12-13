//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//

#ifndef SRC_FLUXRTC_FLUXRTCDTLS_H_
#define SRC_FLUXRTC_FLUXRTCDTLS_H_

#include <ice/FluxRtcSocket.h>
#include <internal/util/fluxrtptype.h>
#include <internal/util/fluxavinfo.h>
#include <internal/util/buffer/FluxBuffer.h>

#if Flux_Enable_Dtls
#include <internal/ssl/FluxSsl.h>

#if !Flux_Enable_Openssl
#include <mbedtls/entropy.h>
#include <mbedtls/ctr_drbg.h>
#include <mbedtls/error.h>
#include <mbedtls/sha256.h>
#include <mbedtls/md5.h>

struct FluxMbedTimer {
	uint64_t updatedTime = 0;
	uint32_t int_ms = 0;
	uint32_t fin_ms = 0;
};
#endif

#include <internal/util/sys/FluxSRtp.h>
#include <internal/util/sys/FluxThread.h>

#include <cstdint>
#include <thread>

typedef enum {
	FluxDtlsRoleClient,
	FluxDtlsRoleServer
} FluxDtlsRole;

typedef enum {
	FluxDtlsStateInit,              // Start.
	FluxDtlsStateClientHello,       // Should start ARQ thread.
	FluxDtlsStateServerHello,       // We are in the first ARQ state.
	FluxDtlsStateClientCertificate, // Should start ARQ thread again.
	FluxDtlsStateServerDone,        // We are in the second ARQ state.
	FluxDtlsStateClientDone,        // Done.
} FluxDtlsState;

typedef enum {
	FluxDtlsVersionAuto = -1,
	FluxDtlsVersion1_0,
	FluxDtlsVersion1_2
} FluxDtlsVersion;

struct FluxDtlsSession {
	FluxDtlsState state = FluxDtlsStateInit;
	FluxDtlsVersion version = FluxDtlsVersionAuto;
	fluxbool handshake_done = fluxfalse;
	fluxbool isRecvAlert = fluxfalse;
	fluxbool isSendAlert = fluxfalse;

	fluxbool isStart = fluxfalse;
	fluxbool isLoop = fluxfalse;
	fluxbool reset_timer_ = fluxfalse;
	fluxbool isControlled = fluxfalse;

	int32_t uid = 0;
	std::thread handshakeThread;

	FluxRtcSocket* sock = nullptr;
	fluxrtc::SrtpSession* srtp = nullptr;
	FluxSslCallback* sslCallback = nullptr;
	FluxCertificate* cert = nullptr;

#if Flux_Enable_Openssl
	SSL_CTX* sslctx = nullptr;
	SSL* ssl = nullptr;

	BIO* bioIn = nullptr;
	BIO* bioOut = nullptr;
#else
	FluxMbedTimer mbtimer{};
	mbedtls_ssl_context* ssl = nullptr;
	mbedtls_ssl_config* sslConfig = nullptr;
	mbedtls_entropy_context* entropy = nullptr;
	mbedtls_ctr_drbg_context* ctrDrbg = nullptr;
	mbedtls_tls_prf_types tlsPrf{};
	mbedtls_tls_prf_types srtpPrf{};
	uint8_t masterSecret[48]{};
	void* datachannel = nullptr;
	uint8_t randBytes[2 * 32]{};
	uint8_t buffer[kRtpPacketSize]{};
	int32_t bufferLen = 0;
#endif
};

class FluxRtcDtls {
public:
	FluxRtcDtls() = default;
	~FluxRtcDtls();

	FluxRtcDtls(const FluxRtcDtls&) = delete;
	FluxRtcDtls& operator=(const FluxRtcDtls&) = delete;
	FluxRtcDtls(FluxRtcDtls&&) = delete;
	FluxRtcDtls& operator=(FluxRtcDtls&&) = delete;

	int32_t init(int32_t isControlled);
	void destroy();

	[[nodiscard]] bool isInitialized() const noexcept { return initialized_; }

	void start();
	void stop();
	int32_t doHandshake();
	int32_t startHandShake();

	int32_t processData(void* user, char* p, int32_t len);

	int32_t sendDtlsAlert();
	int32_t filterData(uint8_t* data, int32_t size);
	int32_t getSrtpKey(char* recv_key, int* precvkeylen, char* send_key, int* psendkeylen);
	int32_t sendSctpData(uint8_t* pdata, int32_t nb);

	FluxDtlsSession session{};

private:
	bool initialized_ = false;
};

#endif
#endif /* SRC_FLUXRTC_FLUXRTCDTLS_H_ */
