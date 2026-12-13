//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#pragma once

#include <internal/util/fluxtype.h>

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace fluxrtc::str {

/// Splits @p text on every occurrence of @p delimiter (preserving empty fields between adjacent delimiters).
[[nodiscard]] std::vector<std::string> split(std::string_view text, char delimiter);

/// Splits @p text on the first occurrence of @p delimiter (returns 2 elements if found, else empty).
[[nodiscard]] std::vector<std::string> splitFirst(std::string_view text, char delimiter);

/// Splits @p text by substring @p delimiter.
[[nodiscard]] std::vector<std::string> splitBy(std::string_view text, std::string_view delimiter);

/// Splits @p text on any character in @p delimiters, skipping empty tokens (non-mutating replacement for strtok).
[[nodiscard]] std::vector<std::string> splitAny(std::string_view text, std::string_view delimiters);

/// Returns a copy of @p text with every occurrence of @p from replaced by @p to.
[[nodiscard]] std::string replace(std::string_view text, std::string_view from, std::string_view to);

/// Replaces every occurrence of @p from with @p to in-place.
void replaceInPlace(std::string& text, std::string_view from, std::string_view to);

/// Replaces every occurrence of @p from with @p to and writes the null-terminated result into @p dst.
void replaceInto(std::string_view src, char* dst, std::string_view from, std::string_view to);

/// Generates a random alphanumeric string of @p length characters.
[[nodiscard]] std::string randomAlphaNum(size_t length);

/// Writes @p length random alphanumeric characters into @p dst (does not append a null terminator).
void fillRandomAlphaNum(char* dst, size_t length);

/// Generates a random decimal-digit string of @p length characters.
[[nodiscard]] std::string randomDigits(size_t length);

/// Writes @p length random decimal-digit characters into @p dst (does not append a null terminator).
void fillRandomDigits(char* dst, size_t length);

/// Formats a signed 64-bit integer as decimal string.
[[nodiscard]] std::string toString(int64_t value);

/// Formats a signed 32-bit integer into @p dst (up to @p dstSize bytes including null terminator).
void formatInt(int32_t value, char* dst, size_t dstSize);

/// Formats an unsigned 32-bit integer into @p dst (up to @p dstSize bytes including null terminator).
void formatUint(uint32_t value, char* dst, size_t dstSize);

/// Parses a signed decimal integer with optional leading whitespace and +/- sign.
[[nodiscard]] int64_t parseInt64(std::string_view text) noexcept;

/// Case-insensitive ASCII equality comparison.
[[nodiscard]] bool equalsIgnoreCase(std::string_view lhs, std::string_view rhs) noexcept;

/// Case-insensitive ASCII prefix check: returns true if @p text starts with @p prefix.
[[nodiscard]] bool startsWithIgnoreCase(std::string_view text, std::string_view prefix) noexcept;

/// Reads a single LF/CRLF-terminated line from @p buf into @p line (null-terminated).
/// Returns true if a newline was found within @p lineSize bytes.
[[nodiscard]] bool readLine(const char* buf, char* line, size_t lineSize) noexcept;

/// Returns the 1-based index of the first occurrence of @p ch in @p text, or 0 if not found.
[[nodiscard]] int32_t findCharIndex(std::string_view text, char ch) noexcept;

/// Scans backwards up to @p maxSteps bytes from @p ptr for @p ch; returns 1-based offset or 0.
[[nodiscard]] int32_t findCharReverse(const char* ptr, char ch, int32_t maxSteps) noexcept;

/// Returns the 0-based index of the first ASCII digit in @p text, or -1 if none.
[[nodiscard]] int32_t findFirstDigit(std::string_view text) noexcept;

/// Strips leading ASCII space (' ') characters in-place.
void trimLeadingSpaces(std::string& text);

} // namespace fluxrtc::str
