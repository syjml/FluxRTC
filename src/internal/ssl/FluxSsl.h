//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#pragma once

#include <internal/util/fluxtype.h>

#if Flux_Enable_Openssl
#include <internal/ssl/FluxOpenssl.h>
#else
#include <internal/ssl/FluxMbedtls.h>
#endif

#include <cstddef>
#include <cstdint>
#include <string_view>

namespace fluxrtc::ssl {

#if Flux_Enable_Dtls

int32_t hmacEncode(std::string_view algo,
                   std::string_view key,
                   std::string_view input,
                   uint8_t* output,
                   uint32_t& outputLength);

int32_t md5(const uint8_t* input, size_t inputLen, uint8_t* output);

void initSrtp();
void shutdownSrtp();

/// Thread-safe reference-counted global DTLS certificate pool.
class GlobalCertificate {
public:
	static Certificate* acquire();
	static void release();
	static void ensureInitialized();
	static void setUserManaged(bool userManaged);
	static void destroyUserManaged();
};

#endif

} // namespace fluxrtc::ssl
