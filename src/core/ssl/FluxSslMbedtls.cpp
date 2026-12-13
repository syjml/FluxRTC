//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//

#include <internal/ssl/FluxSsl.h>
#include <internal/util/sys/FluxLog.h>

#if !Flux_Enable_Openssl
#if Flux_Enable_Dtls

#include <mbedtls/ctr_drbg.h>
#include <mbedtls/entropy.h>
#include <mbedtls/error.h>
#include <mbedtls/md.h>
#include <mbedtls/md5.h>
#include <mbedtls/sha256.h>
#include <srtp2/srtp.h>

#include <array>
#include <cstdio>
#include <ctime>
#include <string>

namespace fluxrtc::ssl {

namespace {

int32_t g_srtpInited = -1;

mbedtls_md_type_t resolveMdType(std::string_view algo) noexcept {
	if (algo == "sha1") return MBEDTLS_MD_SHA1;
	if (algo == "sha256") return MBEDTLS_MD_SHA256;
	if (algo == "sha512") return MBEDTLS_MD_SHA512;
	if (algo == "sha224") return MBEDTLS_MD_SHA224;
	if (algo == "sha384") return MBEDTLS_MD_SHA384;
	if (algo == "md5") return MBEDTLS_MD_MD5;
	return MBEDTLS_MD_NONE;
}

void formatDateStr(std::time_t ts, char* str, size_t strSize) {
	std::tm* ntm = std::localtime(&ts);
	if (ntm == nullptr) {
		if (strSize > 0) str[0] = '\0';
		return;
	}
	std::snprintf(str, strSize, "%04d%02d%02d%02d%02d%02d",
	              ntm->tm_year + 1900, ntm->tm_mon + 1, ntm->tm_mday,
	              ntm->tm_hour, ntm->tm_min, ntm->tm_sec);
}

struct MbedtlsBuildContext {
	mbedtls_entropy_context entropy{};
	mbedtls_ctr_drbg_context ctrDrbg{};
	mbedtls_mpi serial{};
	mbedtls_x509write_cert tmpCert{};

	MbedtlsBuildContext() {
		mbedtls_entropy_init(&entropy);
		mbedtls_ctr_drbg_init(&ctrDrbg);
		mbedtls_mpi_init(&serial);
		mbedtls_x509write_crt_init(&tmpCert);
	}

	~MbedtlsBuildContext() {
		mbedtls_x509write_crt_free(&tmpCert);
		mbedtls_mpi_free(&serial);
		mbedtls_ctr_drbg_free(&ctrDrbg);
		mbedtls_entropy_free(&entropy);
	}

	MbedtlsBuildContext(const MbedtlsBuildContext&) = delete;
	MbedtlsBuildContext& operator=(const MbedtlsBuildContext&) = delete;
};

} // namespace

int32_t hmacEncode(std::string_view algo,
                   std::string_view key,
                   std::string_view input,
                   uint8_t* output,
                   uint32_t& outputLength) {
	const mbedtls_md_type_t mdType = resolveMdType(algo);
	const mbedtls_md_info_t* mdInfo = mbedtls_md_info_from_type(mdType);
	if (mdInfo == nullptr) {
		fluxrtc::log::error("hmacEncode unknown algo=%.*s",
		                    static_cast<int>(algo.size()), algo.data());
		outputLength = 0;
		return 1;
	}

	const int32_t err = mbedtls_md_hmac(
	    mdInfo,
	    reinterpret_cast<const uint8_t*>(key.data()), key.size(),
	    reinterpret_cast<const uint8_t*>(input.data()), input.size(),
	    output);
	if (err != Flux_Ok) {
		fluxrtc::log::error("mbedtls_md_hmac fail");
	}
	outputLength = static_cast<uint32_t>(mbedtls_md_get_size(mdInfo));
	return err;
}

int32_t md5(const uint8_t* input, size_t inputLen, uint8_t* output) {
#if Flux_Mbedtls_3
	return mbedtls_md5(input, inputLen, output);
#else
	mbedtls_md5_ret(input, inputLen, output);
	return Flux_Ok;
#endif
}

void initSrtp() {
	if (g_srtpInited == -1) {
		g_srtpInited = srtp_init();
		if (g_srtpInited != 0) {
			fluxrtc::log::error("srtp init fail");
		} else {
			fluxrtc::log::trace("\nsrtp init success!\n");
		}
	}
}

void shutdownSrtp() {
	if (g_srtpInited != -1) {
		srtp_shutdown();
		g_srtpInited = -1;
	}
}

Certificate::~Certificate() {
	destroy();
}

void Certificate::destroy() noexcept {
	if (cert_ != nullptr) {
		mbedtls_x509_crt_free(cert_);
		delete cert_;
		cert_ = nullptr;
	}
	if (pkey_ != nullptr) {
		mbedtls_pk_free(pkey_);
		delete pkey_;
		pkey_ = nullptr;
	}
	fingerprint_.clear();
}

int32_t Certificate::generate() {
	if (cert_ != nullptr && pkey_ != nullptr) {
		return Flux_Ok;
	}

	destroy();
	ecdsaMode_ = true;
	initSrtp();

	cert_ = new mbedtls_x509_crt{};
	pkey_ = new mbedtls_pk_context{};
	mbedtls_x509_crt_init(cert_);
	mbedtls_pk_init(pkey_);

	MbedtlsBuildContext ctx;
	int32_t err = mbedtls_ctr_drbg_seed(&ctx.ctrDrbg, mbedtls_entropy_func, &ctx.entropy, nullptr, 0);
	if (err != Flux_Ok) {
		fluxrtc::log::error("mbedtls_ctr_drbg_seed fail");
		destroy();
		return err;
	}

	if (ecdsaMode_) {
		if (mbedtls_pk_setup(pkey_, mbedtls_pk_info_from_type(MBEDTLS_PK_ECKEY)) != Flux_Ok ||
		    mbedtls_ecp_gen_key(MBEDTLS_ECP_DP_SECP256R1,
		                        mbedtls_pk_ec(*pkey_),
		                        mbedtls_ctr_drbg_random,
		                        &ctx.ctrDrbg) != Flux_Ok) {
			fluxrtc::log::error("certificate create eckey fail");
			destroy();
			return 1;
		}
	} else {
		if (mbedtls_pk_setup(pkey_, mbedtls_pk_info_from_type(MBEDTLS_PK_RSA)) != Flux_Ok ||
		    mbedtls_rsa_gen_key(mbedtls_pk_rsa(*pkey_),
		                        mbedtls_ctr_drbg_random,
		                        &ctx.ctrDrbg, 1024, 0x10001L) != Flux_Ok) {
			fluxrtc::log::error("certificate create pk_rsa fail");
			destroy();
			return 1;
		}
	}

	std::array<uint8_t, 20> caSn{};
	mbedtls_ctr_drbg_random(&ctx.ctrDrbg, caSn.data(), caSn.size());

	if ((err = mbedtls_mpi_read_binary(&ctx.serial, caSn.data(), caSn.size())) != Flux_Ok) {
		fluxrtc::log::error("mbedtls_mpi_read_binary fail");
		destroy();
		return err;
	}

	const std::time_t tNow = std::time(nullptr) - 2 * 24 * 60 * 60;
	char before[16]{};
	char after[16]{};
	formatDateStr(tNow, before, sizeof(before));
	formatDateStr(tNow + 365 * 24 * 60 * 60, after, sizeof(after));

	if (mbedtls_x509write_crt_set_serial(&ctx.tmpCert, &ctx.serial) != Flux_Ok ||
	    mbedtls_x509write_crt_set_validity(&ctx.tmpCert, before, after) != Flux_Ok ||
	    mbedtls_x509write_crt_set_subject_name(&ctx.tmpCert, "O=FluxRTC,CN=FluxRTC") != Flux_Ok ||
	    mbedtls_x509write_crt_set_issuer_name(&ctx.tmpCert, "O=FluxRTC,CN=FluxRTC") != Flux_Ok) {
		fluxrtc::log::error("crt generate fail(mbedtls_x509write_crt_set_serial)");
		destroy();
		return 1;
	}

	mbedtls_x509write_crt_set_version(&ctx.tmpCert, MBEDTLS_X509_CRT_VERSION_3);
	mbedtls_x509write_crt_set_subject_key(&ctx.tmpCert, pkey_);
	mbedtls_x509write_crt_set_issuer_key(&ctx.tmpCert, pkey_);
	mbedtls_x509write_crt_set_md_alg(&ctx.tmpCert, MBEDTLS_MD_SHA1);

	std::array<uint8_t, 4096> certBuf{};
	const int32_t caLen = mbedtls_x509write_crt_der(
	    &ctx.tmpCert, certBuf.data(), certBuf.size(),
	    mbedtls_ctr_drbg_random, &ctx.ctrDrbg);
	if (caLen < 0) {
		fluxrtc::log::error("crt generate fail(mbedtls_x509write_crt_der), ca length=%04x", caLen);
		destroy();
		return caLen;
	}

	if ((err = mbedtls_x509_crt_parse_der(
	         cert_, certBuf.data() + certBuf.size() - caLen, static_cast<size_t>(caLen))) != Flux_Ok) {
		fluxrtc::log::error("crt generate fail(mbedtls_x509_crt_parse_der), err=%d, err=%04x", err, -err);
		destroy();
		return err;
	}

	std::array<uint8_t, kFluxSha256Length> md{};
#if Flux_Mbedtls_3
	if ((err = mbedtls_sha256(cert_->raw.p, cert_->raw.len, md.data(), 0)) != Flux_Ok) {
#else
	if ((err = mbedtls_sha256_ret(cert_->raw.p, cert_->raw.len, md.data(), 0)) != Flux_Ok) {
#endif
		fluxrtc::log::error("mbedtls_sha256 fail");
		destroy();
		return err;
	}

	fingerprint_.clear();
	fingerprint_.reserve(kFluxSha256Length * 3);
	for (size_t i = 0; i < kFluxSha256Length; ++i) {
		char hex[4]{};
		std::snprintf(hex, sizeof(hex), "%02X", md[i]);
		fingerprint_.append(hex, 2);
		if (i + 1 < kFluxSha256Length) {
			fingerprint_.push_back(':');
		}
	}

	return Flux_Ok;
}

} // namespace fluxrtc::ssl

#endif
#endif
