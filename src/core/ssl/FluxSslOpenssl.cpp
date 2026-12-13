//
// Copyright (c) 2026 Jiang Mengliang guoai
// Created on 2026-12-13
//

#include <internal/ssl/FluxSsl.h>
#include <internal/util/sys/FluxLog.h>
#include <internal/util/sys/FluxMath.h>

#if Flux_Enable_Openssl
#if Flux_Enable_Dtls

#include <openssl/hmac.h>
#include <openssl/md5.h>
#include <srtp2/srtp.h>

#include <array>
#include <cstdio>
#include <cstring>

namespace fluxrtc::ssl {

namespace {

int32_t g_srtpInited = -1;

const EVP_MD* resolveEvpMd(std::string_view algo) noexcept {
	if (algo == "sha512") return EVP_sha512();
	if (algo == "sha256") return EVP_sha256();
	if (algo == "sha1") return EVP_sha1();
	if (algo == "md5") return EVP_md5();
	if (algo == "sha224") return EVP_sha224();
	if (algo == "sha384") return EVP_sha384();
	return nullptr;
}

} // namespace

int32_t hmacEncode(std::string_view algo,
                   std::string_view key,
                   std::string_view input,
                   uint8_t* output,
                   uint32_t& outputLength) {
	const EVP_MD* engine = resolveEvpMd(algo);
	if (engine == nullptr) {
		fluxrtc::log::error("ERROR_RTC_STUN unknown algo=%.*s",
		                    static_cast<int>(algo.size()), algo.data());
		outputLength = 0;
		return 1;
	}

#if !defined(OPENSSL_VERSION_NUMBER) || OPENSSL_VERSION_NUMBER < 0x10100000L
	HMAC_CTX hctx;
	HMAC_CTX_init(&hctx);

	if (HMAC_Init_ex(&hctx, key.data(), static_cast<int>(key.size()), engine, nullptr) < 0) {
		HMAC_CTX_cleanup(&hctx);
		return fluxrtc::log::errorCode(ERROR_TLS, "hmac init failed");
	}
	if (HMAC_Update(&hctx, reinterpret_cast<const uint8_t*>(input.data()), input.size()) < 0) {
		HMAC_CTX_cleanup(&hctx);
		return fluxrtc::log::errorCode(ERROR_TLS, "hmac update failed");
	}
	if (HMAC_Final(&hctx, output, &outputLength) < 0) {
		HMAC_CTX_cleanup(&hctx);
		return fluxrtc::log::errorCode(ERROR_TLS, "hmac final failed");
	}
	HMAC_CTX_cleanup(&hctx);
#else
	HMAC_CTX* ctx = HMAC_CTX_new();
	if (ctx == nullptr) {
		return fluxrtc::log::errorCode(ERROR_TLS, "hmac init failed");
	}
	if (HMAC_Init_ex(ctx, key.data(), static_cast<int>(key.size()), engine, nullptr) < 0) {
		HMAC_CTX_free(ctx);
		return fluxrtc::log::errorCode(ERROR_TLS, "hmac init failed");
	}
	if (HMAC_Update(ctx, reinterpret_cast<const uint8_t*>(input.data()), input.size()) < 0) {
		HMAC_CTX_free(ctx);
		return fluxrtc::log::errorCode(ERROR_TLS, "hmac update failed");
	}
	if (HMAC_Final(ctx, output, &outputLength) < 0) {
		HMAC_CTX_free(ctx);
		return fluxrtc::log::errorCode(ERROR_TLS, "hmac final failed");
	}
	HMAC_CTX_free(ctx);
#endif

	return Flux_Ok;
}

int32_t md5(const uint8_t* input, size_t inputLen, uint8_t* output) {
	MD5(input, inputLen, output);
	return Flux_Ok;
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
	if (eckey_ != nullptr) {
		EC_KEY_free(eckey_);
		eckey_ = nullptr;
	}
	if (pkey_ != nullptr) {
		EVP_PKEY_free(pkey_);
		pkey_ = nullptr;
	}
	if (cert_ != nullptr) {
		X509_free(cert_);
		cert_ = nullptr;
	}
	fingerprint_.clear();
}

int32_t Certificate::generate() {
	if (cert_ != nullptr) {
		return Flux_Ok;
	}

	destroy();
	ecdsaMode_ = true;

#if OPENSSL_VERSION_NUMBER < 0x10100000L
	OpenSSL_add_ssl_algorithms();
#endif
	initSrtp();

	pkey_ = EVP_PKEY_new();
	if (pkey_ == nullptr) {
		return fluxrtc::log::errorCode(ERROR_SSL, "EVP_PKEY_new fail");
	}

	if (!ecdsaMode_) {
		RSA* rsa = RSA_new();
		if (rsa == nullptr) {
			destroy();
			return fluxrtc::log::errorCode(ERROR_SSL, "Certificate rsa create fail");
		}
		BIGNUM* exponent = BN_new();
		if (exponent == nullptr) {
			RSA_free(rsa);
			destroy();
			return fluxrtc::log::errorCode(ERROR_SSL, "Certificate BIGNUM create fail");
		}
		BN_set_word(exponent, RSA_F4);
		RSA_generate_key_ex(rsa, 1024, exponent, nullptr);
		if (EVP_PKEY_set1_RSA(pkey_, rsa) != 1) {
			fluxrtc::log::error("EVP_PKEY_set1_RSA error");
		}
		RSA_free(rsa);
		BN_free(exponent);
	} else {
		eckey_ = EC_KEY_new();
		EC_GROUP* ecgroup = EC_GROUP_new_by_curve_name(NID_X9_62_prime256v1);
#if OPENSSL_VERSION_NUMBER < 0x10100000L
		EC_GROUP_set_asn1_flag(ecgroup, OPENSSL_EC_NAMED_CURVE);
#endif
		if (EC_KEY_set_group(eckey_, ecgroup) != 1) {
			EC_GROUP_free(ecgroup);
			destroy();
			return fluxrtc::log::errorCode(ERROR_SSL, "EC_KEY_set_group error");
		}
		if (EC_KEY_generate_key(eckey_) != 1) {
			EC_GROUP_free(ecgroup);
			destroy();
			return fluxrtc::log::errorCode(ERROR_SSL, "EC_KEY_generate_key error");
		}
		if (EVP_PKEY_set1_EC_KEY(pkey_, eckey_) != 1) {
			EC_GROUP_free(ecgroup);
			destroy();
			return fluxrtc::log::errorCode(ERROR_SSL, "EVP_PKEY_set1_EC_KEY error");
		}
		EC_GROUP_free(ecgroup);
	}

	cert_ = X509_new();
	X509_NAME* subject = X509_NAME_new();
	const int32_t serial = static_cast<int32_t>(fluxrtc::math::randomU64());
	ASN1_INTEGER_set(X509_get_serialNumber(cert_), serial);

	X509_NAME_add_entry_by_txt(subject, "CN", MBSTRING_ASC,
	                           reinterpret_cast<const uint8_t*>("FluxRTC"),
	                           static_cast<int>(std::strlen("FluxRTC")), -1, 0);
	X509_set_issuer_name(cert_, subject);
	X509_set_subject_name(cert_, subject);

	constexpr long kCertDuration = 60L * 60L * 24L * 365L;
	X509_gmtime_adj(X509_get_notBefore(cert_), 0);
	X509_gmtime_adj(X509_get_notAfter(cert_), kCertDuration);

	X509_set_version(cert_, 2);
	if (X509_set_pubkey(cert_, pkey_) != 1) {
		fluxrtc::log::error("X509_set_pubkey error");
	}
	if (X509_sign(cert_, pkey_, EVP_sha1()) == 0) {
		fluxrtc::log::error("X509_sign error");
	}
	X509_NAME_free(subject);

	std::array<uint8_t, EVP_MAX_MD_SIZE> md{};
	uint32_t n = 0;
	X509_digest(cert_, EVP_sha256(), md.data(), &n);

	fingerprint_.clear();
	fingerprint_.reserve(static_cast<size_t>(n) * 3);
	for (uint32_t i = 0; i < n; ++i) {
		char hex[4]{};
		std::snprintf(hex, sizeof(hex), "%02X", md[i]);
		fingerprint_.append(hex, 2);
		if (i + 1 < n) {
			fingerprint_.push_back(':');
		}
	}

	return Flux_Ok;
}

} // namespace fluxrtc::ssl

#endif
#endif
