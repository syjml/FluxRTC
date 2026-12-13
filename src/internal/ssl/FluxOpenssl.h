//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#pragma once

#include <internal/util/fluxtype.h>

#include <cstdint>
#include <string>

#if Flux_Enable_Openssl
#if Flux_Enable_Dtls

#include <openssl/ssl.h>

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

	[[nodiscard]] X509* nativeCert() const noexcept { return cert_; }
	[[nodiscard]] EVP_PKEY* nativeKey() const noexcept { return pkey_; }
	[[nodiscard]] EC_KEY* nativeEcKey() const noexcept { return eckey_; }

private:
	bool ecdsaMode_ = true;
	X509* cert_ = nullptr;
	EVP_PKEY* pkey_ = nullptr;
	EC_KEY* eckey_ = nullptr;
	std::string fingerprint_;
};

} // namespace fluxrtc::ssl

using FluxCertificate = fluxrtc::ssl::Certificate;

#endif
#endif
