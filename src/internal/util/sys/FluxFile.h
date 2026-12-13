//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#pragma once

#include <internal/util/fluxtype.h>

#include <cstddef>
#include <cstdint>
#include <string>

namespace fluxrtc::fs {

/// Returns the current working directory, or empty string on error.
[[nodiscard]] std::string currentPath();

/// Returns "<cwd>/lib", or empty string on error.
[[nodiscard]] std::string libPath();

/// Writes the current working directory into @p path (up to @p maxLen bytes). Returns Flux_Ok on success.
int32_t getCurrentPath(char* path, size_t maxLen = 255);

/// Writes "<cwd>/lib" into @p path (up to @p maxLen bytes). Returns Flux_Ok on success.
int32_t getLibPath(char* path, size_t maxLen = 255);

/// Writes default PEM and key file paths under "<cwd>/lib/" into @p pem and @p key. Returns Flux_Ok on success.
int32_t getCaFilePaths(char* pem, size_t pemMaxLen, char* key, size_t keyMaxLen);

} // namespace fluxrtc::fs
