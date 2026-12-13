//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#include <ssl/FluxRtcDtls.h>

#include <internal/util/sys/FluxSsrc.h>
#include <internal/util/sys/FluxTime.h>
#include <internal/util/sys/FluxLog.h>
#include <time.h>

#include <ice/FluxRtcSocket.h>
#include <rtc/FluxDatachannel.h>

#if Flux_Enable_Dtls
#if !Flux_Enable_Openssl
#include <mbedtls/debug.h>
#include <internal/ssl/FluxMbedtls.h>
int32_t flux_on_handshake_done(FluxDtlsSession *dtls);
int32_t flux_filter_data(FluxDtlsSession *dtls, uint8_t *data, int32_t size) {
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
#if Flux_Mbedtls_3
void flux_dtls_keyCallback( void *user,
		mbedtls_ssl_key_export_type type,
		const unsigned char *secret,
		size_t secret_len,
		const unsigned char client_random[32],
		const unsigned char server_random[32],
		mbedtls_tls_prf_types tls_prf_type ){
#else
int flux_dtls_keyCallback( void *user,
	                                           const unsigned char *secret,
	                                           const unsigned char *kb,
	                                           size_t maclen,
	                                           size_t keylen,
	                                           size_t ivlen,
	                                           const unsigned char client_random[32],
	                                           const unsigned char server_random[32],
	                                           mbedtls_tls_prf_types tls_prf_type ){
#endif
	FluxDtlsSession* session = (FluxDtlsSession*) user;

	std::memcpy(session->masterSecret, secret, sizeof(session->masterSecret));
	std::memcpy(session->randBytes, client_random, 32);
	std::memcpy(session->randBytes + 32, server_random, 32);
	session->tlsPrf=tls_prf_type;
#if !Flux_Mbedtls_3
	return Flux_Ok;
#endif

}

void flux_dtls_set_timer_t( void * user,uint32_t int_ms,uint32_t fin_ms ){
	FluxDtlsSession* session = (FluxDtlsSession*) user;
	FluxMbedTimer* mbtimer = &session->mbtimer;

	mbtimer->int_ms = int_ms * FLUX_UTIME_MILLISECONDS;
	mbtimer->fin_ms = fin_ms * FLUX_UTIME_MILLISECONDS;

	if (fin_ms != 0) {
		mbtimer->updatedTime = fluxrtc::time::uptimeMicros();
	}
}

int flux_dtls_get_timer_t( void * user ){
	FluxDtlsSession* session = (FluxDtlsSession*) user;
	FluxMbedTimer* mbtimer = &session->mbtimer;
	uint64_t elapsedTime = fluxrtc::time::uptimeMicros() - mbtimer->updatedTime;

	if (mbtimer->fin_ms == 0) {
		return -1;
	} else if (elapsedTime >= mbtimer->fin_ms) {
		return 2;
	} else if (elapsedTime >= mbtimer->int_ms) {
		return 1;
	} else {
		return 0;
	}
}



int32_t flux_doHandshake(FluxDtlsSession *dtls) {
	if (dtls->state == FluxDtlsStateClientDone||dtls->handshake_done) {
		return Flux_Ok;
	}

	int32_t ret=mbedtls_ssl_handshake(dtls->ssl);

	if(ret==MBEDTLS_ERR_SSL_WANT_READ||ret==MBEDTLS_ERR_SSL_WANT_WRITE) return Flux_Ok;

	return Flux_Ok;
}


#define SRTP_MASTER_KEY_KEY_LEN  16
#define SRTP_MASTER_KEY_SALT_LEN  14
int32_t flux_get_srtp_key(FluxDtlsSession *session, char *precv_key, int *precvkeylen,
		char *psend_key, int *psendkeylen){

	char* send_key=psend_key;
	char* recv_key=precv_key;
	if(session->isControlled){
		send_key=precv_key;
		recv_key=psend_key;
	}
	size_t offset = 0;

	uint8_t keyingMaterialBuffer[SRTP_MASTER_KEY_KEY_LEN * 2 + SRTP_MASTER_KEY_SALT_LEN * 2];
	mbedtls_dtls_srtp_info negotiatedSRTPProfile;

	if(mbedtls_ssl_tls_prf(session->tlsPrf, session->masterSecret, sizeof(session->masterSecret), "EXTRACTOR-dtls_srtp", session->randBytes,
			sizeof(session->randBytes), keyingMaterialBuffer, sizeof(keyingMaterialBuffer)) != Flux_Ok){
		fluxrtc::log::error("\nmbedtls_ssl_tls_prf fail");

	}



	std::memcpy(send_key, &keyingMaterialBuffer[offset], SRTP_MASTER_KEY_KEY_LEN);
	offset += SRTP_MASTER_KEY_KEY_LEN;

	std::memcpy(recv_key, &keyingMaterialBuffer[offset], SRTP_MASTER_KEY_KEY_LEN);
	offset += SRTP_MASTER_KEY_KEY_LEN;

	std::memcpy(send_key + SRTP_MASTER_KEY_KEY_LEN, &keyingMaterialBuffer[offset], SRTP_MASTER_KEY_SALT_LEN);
	offset += SRTP_MASTER_KEY_SALT_LEN;

	std::memcpy(recv_key + SRTP_MASTER_KEY_KEY_LEN, &keyingMaterialBuffer[offset], SRTP_MASTER_KEY_SALT_LEN);

	mbedtls_ssl_get_dtls_srtp_negotiation_result(session->ssl, &negotiatedSRTPProfile);
#if Flux_Mbedtls_3
	switch (negotiatedSRTPProfile.private_chosen_dtls_srtp_profile) {
#else
	switch(negotiatedSRTPProfile.chosen_dtls_srtp_profile) {
#endif
	case MBEDTLS_TLS_SRTP_AES128_CM_HMAC_SHA1_80:
		session->srtpPrf = static_cast<mbedtls_tls_prf_types>(MBEDTLS_TLS_SRTP_AES128_CM_HMAC_SHA1_80);
		break;
	case MBEDTLS_TLS_SRTP_AES128_CM_HMAC_SHA1_32:
		session->srtpPrf = static_cast<mbedtls_tls_prf_types>(MBEDTLS_TLS_SRTP_AES128_CM_HMAC_SHA1_32);
		break;
	}

	*precvkeylen = SRTP_MASTER_KEY_KEY_LEN + SRTP_MASTER_KEY_SALT_LEN;
	*psendkeylen = SRTP_MASTER_KEY_KEY_LEN + SRTP_MASTER_KEY_SALT_LEN;
	return Flux_Ok;
}


int32_t flux_run_rtcdtls_app(FluxDtlsSession *dtls) {

	int32_t i;
	const int32_t max_loop = 512;
	int32_t arq_count = 0;
	int32_t arq_max_retry = 12 * 2;
	dtls->isStart = 1;
	for (i = 0; arq_count < arq_max_retry && i < max_loop; i++) {
		if (dtls->handshake_done)  goto ret;
		// For DTLS client ARQ, the state should be specified.
#if Flux_Mbedtls_3
		if (dtls->ssl->private_state == MBEDTLS_SSL_HANDSHAKE_OVER)  goto ret;
#else
		if (dtls->ssl->state == MBEDTLS_SSL_HANDSHAKE_OVER)  goto ret;
#endif

		fluxrtc::thread::sleepMillis(50);
		flux_doHandshake(dtls);

		arq_count++;

	}

	ret:
	dtls->isStart = 0;
	return Flux_Ok;
}

void flux_start_rtcdtls(FluxDtlsSession *dtls) {
	if (!dtls)		return;
	if (dtls->handshakeThread.joinable()) {
		dtls->handshakeThread.join();
	}
	dtls->isStart=1;
	flux_doHandshake(dtls);
	try {
		dtls->handshakeThread = std::thread([dtls]() { flux_run_rtcdtls_app(dtls); });
	} catch (...) {
		dtls->isStart = 0;
		fluxrtc::log::error("FluxThread::start could not start thread");
	}
}
void flux_stop_rtcdtls(FluxDtlsSession *dtls) {
	if (!dtls)
		return;
	dtls->isLoop = 0;
	dtls->handshake_done = fluxtrue;
	if (dtls->handshakeThread.joinable()) {
		dtls->handshakeThread.join();
	}
}


int32_t flux_on_handshake_done(FluxDtlsSession *dtls) {
	int32_t err = Flux_Ok;
	char send_key[50];
	char recv_key[50];
	int sendKeyLen = 30;
	int recvKeyLen = 30;
	// Ignore if done.
	if (dtls->state == FluxDtlsStateClientDone)
		return err;

	dtls->isLoop = 0;

	if ((err = flux_get_srtp_key(dtls, recv_key, &recvKeyLen, send_key,	&sendKeyLen)) != Flux_Ok) {
		return err;
	}

	if ((err = dtls->srtp->init(
			std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(recv_key), static_cast<size_t>(recvKeyLen)),
			std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(send_key), static_cast<size_t>(sendKeyLen)))) != Flux_Ok) {
		return fluxrtc::log::errorCode(err, "srtp init");
	}
	// Change to done state.
	dtls->handshake_done = fluxtrue;
	dtls->state = FluxDtlsStateClientDone;
	fluxrtc::log::trace("\ndtls handshake is sucess\n");

	return err;
}

int32_t flux_startHandShake(FluxDtlsSession *dtls) {
	if (flux_doHandshake(dtls))
		return ERROR_RTC_DTLS;

	flux_start_rtcdtls(dtls);

	return Flux_Ok;
}

int32_t flux_process_dtls_data(void* user,FluxDtlsSession *dtls, char *data, int32_t nb_data) {
	fluxbool flag = fluxtrue;
	int32_t ret=0, readBytes = 0;
	int32_t err=Flux_Ok;

	if(dtls->datachannel==NULL)
		dtls->datachannel=user;

	if(dtls->isControlled&&dtls->state != FluxDtlsStateClientDone){
		if(dtls->isStart==0)
			flux_start_rtcdtls(dtls);
	}

	std::memcpy(dtls->buffer+dtls->bufferLen,data,nb_data);
    dtls->bufferLen+=nb_data;

	// read application data
	while (flag && dtls->bufferLen>0) {
		ret = mbedtls_ssl_read(dtls->ssl, (uint8_t*)data + readBytes, (size_t)dtls->bufferLen);

		if (ret > 0) {
			readBytes += ret;
		} else if (ret == 0 || ret == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY) {
			if(ret == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY){
				dtls->isRecvAlert=fluxtrue;
				if (!dtls->isSendAlert && dtls->sslCallback && dtls->sslCallback->sslAlert) {
					dtls->sslCallback->sslAlert(dtls->uid, "warning", "CN");
				}
			}
			flag = fluxfalse;
		} else if (ret == MBEDTLS_ERR_SSL_WANT_READ || ret == MBEDTLS_ERR_SSL_WANT_WRITE) {
			flag = fluxfalse;
		} else {
			fluxrtc::log::error("mbedtls_ssl_read(%d)", ret);
			readBytes = 0;
			err = ERROR_RTC_DTLS;
			flag = fluxfalse;
		}
	}


#if Flux_Mbedtls_3
	if (dtls->ssl->private_state == MBEDTLS_SSL_HANDSHAKE_OVER) {
#else
	if (dtls->ssl->state == MBEDTLS_SSL_HANDSHAKE_OVER) {
#endif
		flux_on_handshake_done(dtls);
	}

	if(dtls->state == FluxDtlsStateClientDone){
#if Flux_Enable_Datachannel
		auto* datachannel = static_cast<FluxDatachannel*>(dtls->datachannel);
		if (datachannel && readBytes > 0)
			datachannel->onMessage(data, readBytes);
#endif
	}

	return err;
}

int32_t flux_sendDtlsAlert(FluxDtlsSession *session) {
	if (!session)		return ERROR_RTC_DTLS;
	while (mbedtls_ssl_close_notify(session->ssl) == MBEDTLS_ERR_SSL_WANT_WRITE) {

	}

	return Flux_Ok;
}


int32_t flux_dtls_sendSctpData(FluxDtlsSession* dtls,uint8_t* pdata, int32_t dataLen){
	int32_t err=Flux_Ok;
	int32_t writtenBytes=0,	 len = 0;
	int32_t ret=0;
	fluxbool flag=fluxtrue;
	while ( flag&&writtenBytes < dataLen) {
		len = flux_min(dataLen - writtenBytes, mbedtls_ssl_get_max_out_record_payload(dtls->ssl));
		ret = mbedtls_ssl_write(dtls->ssl, pdata + writtenBytes, len);
		if (ret > 0) {
			writtenBytes += ret;
		} else if (ret == MBEDTLS_ERR_SSL_WANT_READ || ret == MBEDTLS_ERR_SSL_WANT_WRITE) {
			flag = fluxfalse;
		} else {
			fluxrtc::log::error("mbedtls_ssl_write(%d)", ret);
			writtenBytes = 0;
			err = ERROR_RTC_DTLS;
			flag = fluxfalse;
		}
	}



	return err;

}

int32_t flux_dtls_mbed_sendCallback(void* user, const unsigned char* data, size_t len)
{
	FluxDtlsSession* dtls = (FluxDtlsSession*) user;

	if (len > 0 && dtls->sock->write((char*)data, len) != Flux_Ok) {
		return fluxrtc::log::errorCode(0, "error dtls send size=%zu", len);
	}
	flux_filter_data(dtls,(uint8_t*)data,len);
	return len;
}

int32_t flux_dtls_mbed_receiveCallback(void* user, unsigned char* buf, size_t len)
{
	FluxDtlsSession* dtls = (FluxDtlsSession*) user;
	uint32_t dataLen = 0;
	if(user==NULL)
		return MBEDTLS_ERR_SSL_WANT_READ;

	// Non-blocking BIO: "no data yet" must be WANT_READ. Returning 0 means EOF to
	// mbedtls and surfaced as MBEDTLS_ERR_SSL_CONN_EOF (-0x7280) after the handshake.
	if(dtls->bufferLen==0)
		return MBEDTLS_ERR_SSL_WANT_READ;

	dataLen=flux_min(dtls->bufferLen,len);
	std::memcpy(buf,dtls->buffer,dataLen);

	dtls->bufferLen-=dataLen;
	if(dtls->bufferLen<0)
		dtls->bufferLen=0;
	if(dtls->bufferLen>0)
		std::memmove(dtls->buffer,dtls->buffer+dataLen,dtls->bufferLen);
	return dataLen;
}

mbedtls_ssl_srtp_profile FLUX_SRTP_SUPPORTED_PROFILES[] = {
		MBEDTLS_TLS_SRTP_AES128_CM_HMAC_SHA1_80,
		MBEDTLS_TLS_SRTP_AES128_CM_HMAC_SHA1_32,
		MBEDTLS_TLS_SRTP_UNSET,
};
void flux_dtls_debug(void *user, int level, const char *file, int line, const char *str){
	fluxrtc::log::trace("\n%s,%d:,%s",file,line,str);
}
void flux_dtls_mbed_initDtls(FluxDtlsSession* session){
	fluxrtc::log::trace("\n dtls is mbedtls");
	mbedtls_entropy_init(session->entropy);
	mbedtls_ctr_drbg_init(session->ctrDrbg);
	mbedtls_ssl_config_init(session->sslConfig);
	mbedtls_ssl_init(session->ssl);

	mbedtls_ctr_drbg_set_prediction_resistance(session->ctrDrbg, MBEDTLS_CTR_DRBG_PR_ON);
	if(mbedtls_ctr_drbg_seed(session->ctrDrbg, mbedtls_entropy_func, session->entropy, NULL, 0) !=Flux_Ok){
		fluxrtc::log::error("create ssl(mbedtls_ctr_drbg_seed) fail");
	}

	// init ssl config
	if(mbedtls_ssl_config_defaults(session->sslConfig, session->isControlled ? MBEDTLS_SSL_IS_SERVER : MBEDTLS_SSL_IS_CLIENT,
			MBEDTLS_SSL_TRANSPORT_DATAGRAM, MBEDTLS_SSL_PRESET_DEFAULT)!=Flux_Ok){
		fluxrtc::log::error("create ssl(mbedtls_ssl_config_defaults) fail");
	}

	mbedtls_ssl_conf_authmode(session->sslConfig, MBEDTLS_SSL_VERIFY_OPTIONAL);
	mbedtls_ssl_conf_rng(session->sslConfig, mbedtls_ctr_drbg_random, session->ctrDrbg);

	if (mbedtls_ssl_conf_own_cert(session->sslConfig,
	                              session->cert->nativeCert(),
	                              session->cert->nativeKey()) != Flux_Ok) {
		fluxrtc::log::error("mbedtls set certificate fail");
	}

	//mbedtls_ssl_conf_dbg(session->sslConfig,flux_dtls_debug,session);
	//mbedtls_debug_set_threshold(5);

	mbedtls_ssl_conf_dtls_cookies(session->sslConfig, NULL, NULL, NULL);


	if(mbedtls_ssl_conf_dtls_srtp_protection_profiles(session->sslConfig, FLUX_SRTP_SUPPORTED_PROFILES)!=Flux_Ok){
		fluxrtc::log::error("mbedtls_ssl_conf_dtls_srtp_protection_profiles  fail");
	}
#if Flux_Mbedtls_3
	mbedtls_ssl_set_export_keys_cb(session->ssl, flux_dtls_keyCallback, session);
#else

	mbedtls_ssl_conf_export_keys_ext_cb(session->sslConfig, flux_dtls_keyCallback, session);
#endif

	if(mbedtls_ssl_setup(session->ssl, session->sslConfig) !=Flux_Ok){
		fluxrtc::log::error("create ssl ctx(mbedtls_ssl_setup) fail");
	}
	mbedtls_ssl_set_mtu(session->ssl, kRtpPacketSize);
	mbedtls_ssl_set_bio(session->ssl, session, flux_dtls_mbed_sendCallback, flux_dtls_mbed_receiveCallback,NULL);
	mbedtls_ssl_set_timer_cb(session->ssl, session, flux_dtls_set_timer_t, flux_dtls_get_timer_t);


}


FluxRtcDtls::~FluxRtcDtls() {
	destroy();
}

int32_t FluxRtcDtls::init(int32_t isControlled) {
	if (initialized_) {
		destroy();
	}

	session.version = FluxDtlsVersionAuto;
	session.reset_timer_ = fluxfalse;
	session.handshake_done = fluxfalse;
	session.isRecvAlert = fluxfalse;
	session.isSendAlert = fluxfalse;

	session.isStart = fluxfalse;
	session.isLoop = fluxfalse;

	session.isControlled = isControlled;
	session.state = FluxDtlsStateInit;

	session.ssl = static_cast<mbedtls_ssl_context*>(std::calloc(1, sizeof(mbedtls_ssl_context)));
	session.ctrDrbg = static_cast<mbedtls_ctr_drbg_context*>(std::calloc(1, sizeof(mbedtls_ctr_drbg_context)));
	session.entropy = static_cast<mbedtls_entropy_context*>(std::calloc(1, sizeof(mbedtls_entropy_context)));
	session.sslConfig = static_cast<mbedtls_ssl_config*>(std::calloc(1, sizeof(mbedtls_ssl_config)));

	std::memset(session.buffer, 0, sizeof(session.buffer));
	session.bufferLen = 0;

	flux_dtls_mbed_initDtls(&session);
	initialized_ = true;
	return Flux_Ok;
}

void FluxRtcDtls::destroy() {
	flux_stop_rtcdtls(&session);
	if (session.entropy) mbedtls_entropy_free(session.entropy);
	if (session.ctrDrbg) mbedtls_ctr_drbg_free(session.ctrDrbg);
	if (session.sslConfig) mbedtls_ssl_config_free(session.sslConfig);
	if (session.ssl) mbedtls_ssl_free(session.ssl);
	std::free(session.entropy);
	session.entropy = nullptr;
	std::free(session.ctrDrbg);
	session.ctrDrbg = nullptr;
	std::free(session.sslConfig);
	session.sslConfig = nullptr;
	std::free(session.ssl);
	session.ssl = nullptr;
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
	return initialized_ ? flux_doHandshake(&session) : ERROR_RTC_DTLS;
}

int32_t FluxRtcDtls::startHandShake() {
	return initialized_ ? flux_startHandShake(&session) : ERROR_RTC_DTLS;
}

int32_t FluxRtcDtls::processData(void* user, char* p, int32_t len) {
	return initialized_ ? flux_process_dtls_data(user, &session, p, len) : ERROR_RTC_DTLS;
}

int32_t FluxRtcDtls::sendDtlsAlert() {
	return initialized_ ? flux_sendDtlsAlert(&session) : Flux_Ok;
}

int32_t FluxRtcDtls::filterData(uint8_t* data, int32_t size) {
	return initialized_ ? flux_filter_data(&session, data, size) : ERROR_RTC_DTLS;
}

int32_t FluxRtcDtls::getSrtpKey(char* recv_key, int* precvkeylen, char* send_key, int* psendkeylen) {
	return initialized_ ? flux_get_srtp_key(&session, recv_key, precvkeylen, send_key, psendkeylen) : ERROR_RTC_DTLS;
}

int32_t FluxRtcDtls::sendSctpData(uint8_t* pdata, int32_t nb) {
	return initialized_ ? flux_dtls_sendSctpData(&session, pdata, nb) : ERROR_RTC_DTLS;
}

#endif
#endif
