//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#pragma once

#include <internal/util/fluxtype.h>

#include <cstddef>
#include <cstdint>
#include <string>

#if !Flux_Enable_Openssl
#if Flux_Enable_Dtls

#include <mbedtls/ssl.h>
#include <mbedtls/version.h>

inline constexpr size_t kFluxSha256Length = 32;

#if (MBEDTLS_VERSION_NUMBER > 0x03000000)
#define Flux_Mbedtls_3 1 // 0: mbedtls 2.x, 1: mbedtls 3.x
#else
#define Flux_Mbedtls_3 0 // 0: mbedtls 2.x, 1: mbedtls 3.x
#endif

namespace fluxrtc::ssl {

class Certificate {
public:
	Certificate() = default;
	~Certificate();

	Certificate(const Certificate&) = delete;
	Certificate& operator=(const Certificate&) = delete;

	int32_t generate();
	void destroy() noexcept;

	[[nodiscard]] bool isValid() const noexcept { return cert_ != nullptr && pkey_ != nullptr; }
	[[nodiscard]] bool ecdsaMode() const noexcept { return ecdsaMode_; }
	[[nodiscard]] const std::string& fingerprint() const noexcept { return fingerprint_; }

	[[nodiscard]] mbedtls_x509_crt* nativeCert() const noexcept { return cert_; }
	[[nodiscard]] mbedtls_pk_context* nativeKey() const noexcept { return pkey_; }

private:
	bool ecdsaMode_ = true;
	mbedtls_x509_crt* cert_ = nullptr;
	mbedtls_pk_context* pkey_ = nullptr;
	std::string fingerprint_;
};

} // namespace fluxrtc::ssl

using FluxCertificate = fluxrtc::ssl::Certificate;

#endif
#endif
