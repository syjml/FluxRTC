//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#include <ssl/FluxRtcDtls.h>

#include <internal/util/sys/FluxLog.h>
#include <internal/util/sys/FluxSsrc.h>

#include <ice/FluxRtcSocket.h>
#include <rtc/FluxDatachannel.h>
#include <internal/util/fluxrtptype.h>

#include <time.h>

#if Flux_Enable_Openssl
#if Flux_Enable_Dtls
#include <openssl/err.h>

SSL_CTX* flux_build_dtls_ctx(FluxDtlsSession *dtls, char *role);
fluxbool flux_should_reset_timer(FluxDtlsSession *dtls) {
	fluxbool v = dtls->reset_timer_;
    dtls->reset_timer_ = fluxfalse;
	return v;
}
int32_t flux_dtls_verify_callback(int32_t preverify_ok, X509_STORE_CTX *ctx) {

	return 1;
}
void dtls_ssl_on_info(const SSL *ssl, int32_t where, int32_t ret) {
	FluxDtlsSession* dtls = (FluxDtlsSession*)SSL_get_ex_data(ssl, 0);
	const char *method;
	int32_t w = where & ~SSL_ST_MASK;
	if (w & SSL_ST_CONNECT) {
		method = "SSL_connect";
	} else if (w & SSL_ST_ACCEPT) {
		method = "SSL_accept";
	} else {
		method = "undefined";
	}

	int32_t r1 = SSL_get_error(ssl, ret);
	(void)r1;
	if (where & SSL_CB_LOOP) {

	} else if (where & SSL_CB_ALERT) {
		method = (where & SSL_CB_READ) ? "read" : "write";
		const char* type=SSL_alert_type_string_long(ret);
		const char* desc=SSL_alert_desc_string(ret);
		// @see https://www.openssl.org/docs/man1.0.2/man3/SSL_alert_type_string_long.html
		if(std::strcmp(type,"warning")==0&&std::strcmp(desc,"CN")==0){
			dtls->isRecvAlert=fluxtrue;
		}
		// Notify the DTLS to handle the ALERT message, which maybe means media connection disconnect.
		fluxrtc::log::info("dtls info method=%s,retcode=%d,type==%s,desc==%s",method,ret,			type,desc );

		if (!dtls->isSendAlert && dtls->sslCallback && dtls->sslCallback->sslAlert)
			dtls->sslCallback->sslAlert(dtls->uid, type ? type : "", desc ? desc : "");


	}
}

uint32_t dtls_timer_cb(SSL *dtls, uint32_t previous_us) {
	FluxDtlsSession *dtls_impl = (FluxDtlsSession*) SSL_get_ex_data(dtls, 0);
	// Double the timeout. Note that it can be 0.
	uint32_t timeout_us = previous_us * 2;
	if (!dtls_impl)
		return fluxrtc::log::errorCode(ERROR_RTC_DTLS, "FluxRtcDtls is null");

	// If previous_us is 0, for example, the HelloVerifyRequest, we should response it ASAP.
	// When got ServerHello, we should reset the timer.
	if (previous_us == 0 || flux_should_reset_timer(dtls_impl)) {
		timeout_us = 50 * 1000; // in us
	}
	// Never exceed the max timeout.
	timeout_us = flux_min(timeout_us, 30 * 1000 * 1000); // in us
	return timeout_us;
}

int32_t flux_dtls_filter_data(FluxDtlsSession *dtls, uint8_t *data, int32_t size) {
	int32_t err = Flux_Ok;

	if (dtls->state == FluxDtlsStateInit && size > 14 && data[0] == 22
			&& data[13] == 1) {
		dtls->state = FluxDtlsStateClientHello;
		return err;
	}

	if (dtls->state == FluxDtlsStateClientHello && size > 14 && data[0] == 22 && data[13] == 11) {
		dtls->state = FluxDtlsStateClientCertificate;
        dtls->reset_timer_ = fluxtrue;
		fluxrtc::log::trace("\nDTLS: Reset the timer for ServerHello");
		return err;
	}

	return err;
}




#define SRTP_MASTER_KEY_KEY_LEN  16
#define SRTP_MASTER_KEY_SALT_LEN  14
int32_t flux_dtls_get_srtp_key(FluxDtlsSession *dtls, char *precv_key, int *precvkeylen,
		char *psend_key, int *psendkeylen) {
	int32_t err = Flux_Ok;
	size_t offset = 0;
	uint8_t material[SRTP_MASTER_KEY_LEN * 2] = { 0 }; // client(SRTP_MASTER_KEY_KEY_LEN + SRTP_MASTER_KEY_SALT_LEN) + server
	static const char *dtls_srtp_lable = "EXTRACTOR-dtls_srtp";
	if (!SSL_export_keying_material(dtls->ssl, material, sizeof(material),
			dtls_srtp_lable, std::strlen(dtls_srtp_lable), NULL, 0, 0)) {
		return fluxrtc::log::errorCode(ERROR_RTC_SRTP_INIT, "SSL export key r0=%lu",
				ERR_get_error());
	}
	char* send_key=psend_key;
	char* recv_key=precv_key;
	if(dtls->isControlled){
		send_key=precv_key;
		recv_key=psend_key;
	}


	std::memcpy(send_key, material, SRTP_MASTER_KEY_KEY_LEN);
	offset += SRTP_MASTER_KEY_KEY_LEN;

	std::memcpy(recv_key, material + offset, SRTP_MASTER_KEY_KEY_LEN);
	offset += SRTP_MASTER_KEY_KEY_LEN;

	std::memcpy(send_key + SRTP_MASTER_KEY_KEY_LEN, material + offset,SRTP_MASTER_KEY_SALT_LEN);
	offset += SRTP_MASTER_KEY_SALT_LEN;

	std::memcpy(recv_key + SRTP_MASTER_KEY_KEY_LEN, material + offset,SRTP_MASTER_KEY_SALT_LEN);

	*precvkeylen = SRTP_MASTER_KEY_KEY_LEN + SRTP_MASTER_KEY_SALT_LEN;
	*psendkeylen = SRTP_MASTER_KEY_KEY_LEN + SRTP_MASTER_KEY_SALT_LEN;
	return err;
}


int32_t flux_run_rtcdtls_app(FluxDtlsSession *dtls) {

	int32_t i;
	int32_t err = Flux_Ok;
	const int32_t max_loop = 512;
	int32_t arq_count = 0;
	int32_t arq_max_retry = 12 * 2;
	dtls->isStart = fluxtrue;
	for (i = 0; arq_count < arq_max_retry && i < max_loop; i++) {
		if (dtls->handshake_done) {
			dtls->isStart = 0;
			return err;
		}

		// For DTLS client ARQ, the state should be specified.
		if (dtls->state != FluxDtlsStateClientHello
				&& dtls->state != FluxDtlsStateClientCertificate) {
			return err;
		}

		// If there is a timeout in progress, it sets *out to the time remaining
		// and returns one. Otherwise, it returns zero.
		int32_t r0 = 0;
		struct timeval to = { 0 };
		if ((r0 = DTLSv1_get_timeout(dtls->ssl, &to)) == 0) {
			// No timeout, for example?, wait for a default 50ms.
			fluxrtc::thread::sleepMillis(50);
			continue;
		}
		int64_t timeout = to.tv_sec + to.tv_usec;

		if (timeout > 0) {
			timeout = flux_min(100 * FLUX_UTIME_MILLISECONDS, timeout);
			timeout = flux_max(50 * FLUX_UTIME_MILLISECONDS, timeout);
			fluxrtc::thread::sleepMicros(static_cast<uint64_t>(timeout));
			continue;
		}

		r0 = BIO_reset(dtls->bioOut);
		int32_t r1 = SSL_get_error(dtls->ssl, r0);
		if (r0 != 1) {
			return fluxrtc::log::errorCode(ERROR_OpenSslBIOReset,
					"OpenSslBIORese BIO_reset r0=%d, r1=%d", r0, r1);
		}

		r0 = DTLSv1_handle_timeout(dtls->ssl);
		r1 = SSL_get_error(dtls->ssl, r0);
		if (r0 == 0) {
			continue; // No timeout had expired.
		}
		if (r0 != 1) {
			return fluxrtc::log::errorCode(ERROR_RTC_DTLS,
					"dtls error ARQ r0=%d, r1=%d", r0, r1);

		}

		uint8_t *data = NULL;
		int32_t size = BIO_get_mem_data(dtls->bioOut, (char** )&data);
		arq_count++;

		if (size > 0&& (err = dtls->sock->write((char*)data, size)) != Flux_Ok) {
			return fluxrtc::log::errorCode(ERROR_RTC_DTLS, "error dtls send size=%u",size);
		}
	}
	dtls->isStart = fluxfalse;
	return Flux_Ok;
}
void flux_start_rtcdtls(FluxDtlsSession *dtls) {
	if (!dtls)
		return;
	if (dtls->handshakeThread.joinable()) {
		dtls->handshakeThread.join();
	}
	try {
		dtls->handshakeThread = std::thread([dtls]() { flux_run_rtcdtls_app(dtls); });
	} catch (...) {
		fluxrtc::log::error("FluxThread::start could not start thread");
	}
}
void flux_stop_rtcdtls(FluxDtlsSession *dtls) {
	if (!dtls)
		return;
	dtls->isLoop = fluxfalse;
	if (dtls->handshakeThread.joinable()) {
		dtls->handshakeThread.join();
	}
}

SSL_CTX* flux_build_dtls_ctx(FluxDtlsSession *dtls, char *role) {
	SSL_CTX *dtls_ctx;
#if OPENSSL_VERSION_NUMBER < 0x10002000L // v1.0.2
	dtls_ctx = SSL_CTX_new(DTLSv1_method());
#else
	if (dtls->version == FluxDtlsVersion1_2) {
		if (std::strcmp(role, "active") == 0) {
			dtls_ctx = SSL_CTX_new(DTLS_client_method());
		} else {
			dtls_ctx = SSL_CTX_new(DTLS_server_method());
		}
	} else {
		// FluxDtlsVersionAuto, use version-flexible DTLS methods
		dtls_ctx = SSL_CTX_new(DTLS_method());
	}
#endif

	if (dtls->cert->ecdsaMode()) { // By ECDSA, https://stackoverflow.com/a/6006898
#if OPENSSL_VERSION_NUMBER >= 0x10002000L // v1.0.2
		// For ECDSA, we could set the curves list.
		// @see https://www.openssl.org/docs/man1.0.2/man3/SSL_CTX_set1_curves_list.html
		SSL_CTX_set1_curves_list(dtls_ctx, "P-521:P-384:P-256");
#endif

		// For openssl <1.1, we must set the ECDH manually.
		// @see https://stackoverrun.com/cn/q/10791887
#if OPENSSL_VERSION_NUMBER < 0x10100000L // v1.1.x
    #if OPENSSL_VERSION_NUMBER < 0x10002000L // v1.0.2
        SSL_CTX_set_tmp_ecdh(dtls_ctx, _srs_rtc_dtls_certificate->get_ecdsa_key());
    #else
        SSL_CTX_set_ecdh_auto(dtls_ctx, 1);
    #endif
#endif
	}

	// Setup DTLS context.


	if (SSL_CTX_set_cipher_list(dtls_ctx, "ALL") != 1)
		fluxrtc::log::error("SSL_CTX_set_cipher_list error");

	if (SSL_CTX_use_certificate(dtls_ctx, dtls->cert->nativeCert()) != 1)
		fluxrtc::log::error("SSL_CTX_use_certificate error");

	if (SSL_CTX_use_PrivateKey(dtls_ctx, dtls->cert->nativeKey()) != 1)
		fluxrtc::log::error("SSL_CTX_use_PrivateKey error");

	SSL_CTX_set_verify(dtls_ctx, SSL_VERIFY_PEER | SSL_VERIFY_CLIENT_ONCE,
			flux_dtls_verify_callback);
	SSL_CTX_set_verify_depth(dtls_ctx, 4);
	SSL_CTX_set_read_ahead(dtls_ctx, 1);

	if (SSL_CTX_set_tlsext_use_srtp(dtls_ctx, "SRTP_AES128_CM_SHA1_80")	!= 0)
		fluxrtc::log::error("SSL_CTX_set_tlsext_use_srtp error");


	return dtls_ctx;
}
int32_t flux_dtls_on_handshake_done(FluxDtlsSession *dtls) {
	int32_t err = Flux_Ok;

	// Ignore if done.
	if (dtls->state == FluxDtlsStateClientDone) {
		return err;
	}
	dtls->isLoop = 0;
	char send_key[50];
	char recv_key[50];
	int sendKeyLen = 30;
	int recvKeyLen = 30;
	if ((err = flux_dtls_get_srtp_key(dtls, recv_key, &recvKeyLen, send_key,	&sendKeyLen)) != Flux_Ok) {
		return err;
	}

	if ((err = dtls->srtp->init(
			std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(recv_key), static_cast<size_t>(recvKeyLen)),
			std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(send_key), static_cast<size_t>(sendKeyLen)))) != Flux_Ok) {
		return fluxrtc::log::errorCode(err, "srtp init");
	}
	// Change to done state.
	dtls->state = FluxDtlsStateClientDone;
	return err;
}
int32_t flux_dtls_doHandshake(FluxDtlsSession *dtls) {
	if (dtls->handshake_done) {
		return Flux_Ok;
	}

	int32_t r0 = SSL_do_handshake(dtls->ssl);
	int32_t r1 = SSL_get_error(dtls->ssl, r0);

	// Fatal SSL error, for example, no available suite when peer is DTLS 1.0 while we are DTLS 1.2.
	if (r0 < 0&& (r1 != SSL_ERROR_NONE && r1 != SSL_ERROR_WANT_READ
					&& r1 != SSL_ERROR_WANT_WRITE)) {
		fluxrtc::log::error("ERROR_RTC_DTLS, handshake r0=%d, r1=%d\n", r0, r1);
		return ERROR_RTC_DTLS;
	}

	if (r1 == SSL_ERROR_NONE) {
        dtls->handshake_done = fluxtrue;
		fluxrtc::log::trace("\ndtls handshake is sucess\n");
	}
	uint8_t *data = NULL;
	int32_t size = BIO_get_mem_data(dtls->bioOut, (char** )&data);

	flux_dtls_filter_data(dtls, data, size);

	if (size > 0)	dtls->sock->write((char*) data, size);



	if (dtls->handshake_done) {
		flux_dtls_on_handshake_done(dtls);

	}

	return Flux_Ok;
}
int32_t flux_dtls_startHandShake(FluxDtlsSession *dtls) {
	if (flux_dtls_doHandshake(dtls))
		return ERROR_RTC_DTLS;
	flux_start_rtcdtls(dtls);
	return Flux_Ok;
}

int32_t flux_process_dtls_data(void* user,FluxDtlsSession *dtls, char *data, int32_t nb_data) {
	int32_t i;
	int32_t r0 = 0,r1;
	int32_t err = 0;

	if ((r0 = BIO_reset(dtls->bioIn)) != 1) {
		fluxrtc::log::error("ERROR_OpenSslBIOReset, BIO_in reset r0=%d", r0);
		return ERROR_RTC_DTLS;
	}


	if ((r0 = BIO_reset(dtls->bioOut)) != 1) {
		fluxrtc::log::error("ERROR_OpenSslBIOReset, BIO_out reset r0=%d", r0);
		return ERROR_RTC_DTLS;
	}



	if ((r0 = BIO_write(dtls->bioIn, data, nb_data)) <= 0) {

		fluxrtc::log::error("\nERROR_OpenSslBIOWrite, BIO_write r0=%d", r0);
		return ERROR_RTC_DTLS;
	}


	if ((err = flux_dtls_doHandshake(dtls) != Flux_Ok)) {
		return ERROR_RTC_DTLS;
	}

	for (i = 0; i < 1024 && BIO_ctrl_pending(dtls->bioIn) > 0; i++) {
		char buf[8092];
		r0 = SSL_read(dtls->ssl, buf, sizeof(buf));
		r1 = SSL_get_error(dtls->ssl, r0);
		if (r0 <= 0) {

			if (r1 != SSL_ERROR_WANT_READ && r1 != SSL_ERROR_WANT_WRITE) {
				break;
			}

			uint8_t *data = NULL;
			int32_t size = BIO_get_mem_data(dtls->bioOut, (char** )&data);
			if (size > 0 && dtls->sock)
				dtls->sock->write((char*) data, size);
			continue;
		}else{
			if(user==NULL) continue;
#if Flux_Enable_Datachannel
			if(dtls->state == FluxDtlsStateClientDone){
				auto* datachannel = static_cast<FluxDatachannel*>(user);
				if (datachannel)
					datachannel->onMessage(buf, r0);
			}
#endif


		}

	}

	return Flux_Ok;
}

int32_t flux_sendDtlsAlert(FluxDtlsSession *dtls) {
	int32_t r0,r1;
	if (!dtls)
		return ERROR_RTC_DTLS;
	r0 = SSL_shutdown(dtls->ssl);
	r1 = SSL_get_error(dtls->ssl, r0);
	// Fatal SSL error, for example, no available suite when peer is DTLS 1.0 while we are DTLS 1.2.
	if (r0 < 0
			&& (r1 != SSL_ERROR_NONE && r1 != SSL_ERROR_WANT_READ
					&& r1 != SSL_ERROR_WANT_WRITE)) {
		fluxrtc::log::error("\nERROR_RTC_DTLS, handshake r0=%d, r1=%d\n", r0, r1);
		return ERROR_RTC_DTLS;
	}

	uint8_t *data = NULL;
	int32_t size = BIO_get_mem_data(dtls->bioOut, (char** )&data);
	if (size > 0 && dtls->sock)
		dtls->sock->write((char*) data, size);

	return Flux_Ok;
}


int32_t flux_dtls_sendSctpData(FluxDtlsSession* dtls,uint8_t* pdata, int32_t nb){
	int32_t err = Flux_Ok;
	size_t pending=0;
	uint8_t data[1024*32];
	err= SSL_write(dtls->ssl, pdata, nb);
	if(err!=nb&&SSL_get_error(dtls->ssl,err)==SSL_ERROR_SSL){
		return fluxrtc::log::errorCode(ERROR_RTC_DTLS,"send sctp dtls error:%s",ERR_error_string(SSL_get_error(dtls->ssl,err),NULL));
	}


	if ((pending = BIO_ctrl_pending(dtls->bioOut)) > 0) {
		pending = BIO_read(dtls->bioOut, data, pending);
		if (pending > 0&& (err = dtls->sock->write((char*)data, pending)) != Flux_Ok) {
			return fluxrtc::log::errorCode(ERROR_RTC_DTLS, "error dtls send size=%zu",static_cast<size_t>(pending));
		}
	}


	return err;

}




FluxRtcDtls::~FluxRtcDtls() {
	destroy();
}

int32_t FluxRtcDtls::init(int32_t isControlled) {
	if (initialized_) {
		destroy();
	}

	FluxDtlsSession* dtls = &session;
	dtls->sslctx = nullptr;
	dtls->ssl = nullptr;
	dtls->bioIn = nullptr;
	dtls->bioOut = nullptr;
	dtls->version = FluxDtlsVersionAuto;
	dtls->reset_timer_ = fluxfalse;
	dtls->handshake_done = fluxfalse;
	dtls->isRecvAlert = fluxfalse;
	dtls->isSendAlert = fluxfalse;

	dtls->isStart = fluxfalse;
	dtls->isLoop = fluxfalse;

	dtls->isControlled = isControlled;
	dtls->state = FluxDtlsStateInit;

	fluxrtc::log::trace("\n dtls is openssl");

	dtls->sslctx = flux_build_dtls_ctx(dtls, const_cast<char*>("actpass"));

	if ((dtls->ssl = SSL_new(dtls->sslctx)) == nullptr) {
		fluxrtc::log::error("ERROR_OpenSslCreateSSL, SSL_new dtls");
		return ERROR_RTC_DTLS;
	}

	SSL_set_ex_data(dtls->ssl, 0, dtls);
	SSL_set_info_callback(dtls->ssl, dtls_ssl_on_info);
	SSL_set_options(dtls->ssl, SSL_OP_NO_QUERY_MTU);
	SSL_set_mtu(dtls->ssl, kRtpPacketSize);

	if (isControlled) {
		SSL_set_accept_state(dtls->ssl);
	} else {
		SSL_set_connect_state(dtls->ssl);
		SSL_set_max_send_fragment(dtls->ssl, kRtpPacketSize);
	}

#if OPENSSL_VERSION_NUMBER >= 0x1010102fL // 1.1.1b
	DTLS_set_timer_cb(dtls->ssl, dtls_timer_cb);
#endif

	if ((dtls->bioIn = BIO_new(BIO_s_mem())) == nullptr) {
		fluxrtc::log::error("ERROR_OpenSslBIONew, BIO_new in");
		return ERROR_RTC_DTLS;
	}

	if ((dtls->bioOut = BIO_new(BIO_s_mem())) == nullptr) {
		BIO_free(dtls->bioIn);
		dtls->bioIn = nullptr;
		fluxrtc::log::error("ERROR_OpenSslBIONew, BIO_new out");
		return ERROR_RTC_DTLS;
	}

	SSL_set_bio(dtls->ssl, dtls->bioIn, dtls->bioOut);
	initialized_ = true;
	return Flux_Ok;
}

void FluxRtcDtls::destroy() {
	flux_stop_rtcdtls(&session);

	if (session.sslctx) {
		SSL_CTX_free(session.sslctx);
		session.sslctx = nullptr;
	}

	if (session.ssl) {
		// this function will free bio_in and bio_out
		SSL_free(session.ssl);
		session.ssl = nullptr;
	}
	initialized_ = false;
}

void FluxRtcDtls::start() {
	if (initialized_) {
		flux_start_rtcdtls(&session);
	}
}

void FluxRtcDtls::stop() {
	flux_stop_rtcdtls(&session);
}

int32_t FluxRtcDtls::doHandshake() {
	return initialized_ ? flux_dtls_doHandshake(&session) : ERROR_RTC_DTLS;
}

int32_t FluxRtcDtls::startHandShake() {
	return initialized_ ? flux_dtls_startHandShake(&session) : ERROR_RTC_DTLS;
}

int32_t FluxRtcDtls::processData(void* user, char* p, int32_t len) {
	return initialized_ ? flux_process_dtls_data(user, &session, p, len) : ERROR_RTC_DTLS;
}

int32_t FluxRtcDtls::sendDtlsAlert() {
	return initialized_ ? flux_sendDtlsAlert(&session) : Flux_Ok;
}

int32_t FluxRtcDtls::filterData(uint8_t* data, int32_t size) {
	return initialized_ ? flux_dtls_filter_data(&session, data, size) : ERROR_RTC_DTLS;
}

int32_t FluxRtcDtls::getSrtpKey(char* recv_key, int* precvkeylen, char* send_key, int* psendkeylen) {
	return initialized_ ? flux_dtls_get_srtp_key(&session, recv_key, precvkeylen, send_key, psendkeylen) : ERROR_RTC_DTLS;
}

int32_t FluxRtcDtls::sendSctpData(uint8_t* pdata, int32_t nb) {
	return initialized_ ? flux_dtls_sendSctpData(&session, pdata, nb) : ERROR_RTC_DTLS;
}

#endif
#endif
