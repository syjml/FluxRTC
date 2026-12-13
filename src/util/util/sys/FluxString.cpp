//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#include <internal/util/sys/FluxString.h>
#include <internal/util/sys/FluxMath.h>

#include <cctype>
#include <cstdio>
#include <cstring>

namespace fluxrtc::str {

namespace {

constexpr std::string_view kAlphaNumTable =
    "01234567890123456789012345678901234567890123456789abcdefghijklmnopqrstuvwxyz";
constexpr std::string_view kDigitTable =
    "01234567890123456789012345678901234567890123456789";

inline unsigned char toLowerAscii(char c) noexcept {
    return static_cast<unsigned char>(std::tolower(static_cast<unsigned char>(c)));
}

} // namespace

std::vector<std::string> split(std::string_view text, char delimiter) {
    std::vector<std::string> result;
    size_t start = 0;
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] == delimiter) {
            result.emplace_back(text.substr(start, i - start));
            start = i + 1;
        }
    }
    if (start < text.size()) {
        result.emplace_back(text.substr(start));
    }
    return result;
}

std::vector<std::string> splitFirst(std::string_view text, char delimiter) {
    std::vector<std::string> result;
    const size_t pos = text.find(delimiter);
    if (pos != std::string_view::npos) {
        result.emplace_back(text.substr(0, pos));
        result.emplace_back(text.substr(pos + 1));
    }
    return result;
}

std::vector<std::string> splitBy(std::string_view text, std::string_view delimiter) {
    std::vector<std::string> result;
    if (delimiter.empty()) {
        result.emplace_back(text);
        return result;
    }

    size_t start = 0;
    while (true) {
        const size_t pos = text.find(delimiter, start);
        if (pos == std::string_view::npos) {
            result.emplace_back(text.substr(start));
            break;
        }
        result.emplace_back(text.substr(start, pos - start));
        start = pos + delimiter.size();
    }
    return result;
}

std::vector<std::string> splitAny(std::string_view text, std::string_view delimiters) {
    std::vector<std::string> result;
    if (text.empty() || delimiters.empty()) {
        return result;
    }

    size_t pos = 0;
    while (pos < text.size()) {
        const size_t tokenStart = text.find_first_not_of(delimiters, pos);
        if (tokenStart == std::string_view::npos) {
            break;
        }
        const size_t tokenEnd = text.find_first_of(delimiters, tokenStart);
        if (tokenEnd == std::string_view::npos) {
            result.emplace_back(text.substr(tokenStart));
            break;
        }
        result.emplace_back(text.substr(tokenStart, tokenEnd - tokenStart));
        pos = tokenEnd + 1;
    }
    return result;
}

std::string replace(std::string_view text, std::string_view from, std::string_view to) {
    if (from.empty()) {
        return std::string(text);
    }

    std::string out;
    out.reserve(text.size());
    size_t pos = 0;
    while (pos < text.size()) {
        const size_t found = text.find(from, pos);
        if (found == std::string_view::npos) {
            out.append(text.substr(pos));
            break;
        }
        out.append(text.substr(pos, found - pos));
        out.append(to);
        pos = found + from.size();
    }
    return out;
}

void replaceInPlace(std::string& text, std::string_view from, std::string_view to) {
    if (from.empty()) {
        return;
    }
    size_t pos = 0;
    while ((pos = text.find(from, pos)) != std::string::npos) {
        text.replace(pos, from.size(), to);
        pos += to.size();
    }
}

void replaceInto(std::string_view src, char* dst, std::string_view from, std::string_view to) {
    if (dst == nullptr) {
        return;
    }
    const std::string replaced = replace(src, from, to);
    std::memcpy(dst, replaced.data(), replaced.size());
    dst[replaced.size()] = '\0';
}

std::string randomAlphaNum(size_t length) {
    std::string out(length, '\0');
    fillRandomAlphaNum(out.data(), length);
    return out;
}

void fillRandomAlphaNum(char* dst, size_t length) {
    if (dst == nullptr) {
        return;
    }
    for (size_t i = 0; i < length; ++i) {
        dst[i] = kAlphaNumTable[math::randomU64() % kAlphaNumTable.size()];
    }
}

std::string randomDigits(size_t length) {
    std::string out(length, '\0');
    fillRandomDigits(out.data(), length);
    return out;
}

void fillRandomDigits(char* dst, size_t length) {
    if (dst == nullptr) {
        return;
    }
    for (size_t i = 0; i < length; ++i) {
        dst[i] = kDigitTable[math::randomU64() % kDigitTable.size()];
    }
}

std::string toString(int64_t value) {
    return std::to_string(value);
}

void formatInt(int32_t value, char* dst, size_t dstSize) {
    if (dst == nullptr || dstSize == 0) {
        return;
    }
    std::snprintf(dst, dstSize, "%d", value);
}

void formatUint(uint32_t value, char* dst, size_t dstSize) {
    if (dst == nullptr || dstSize == 0) {
        return;
    }
    std::snprintf(dst, dstSize, "%u", value);
}

int64_t parseInt64(std::string_view text) noexcept {
    size_t i = 0;
    while (i < text.size() && std::isspace(static_cast<unsigned char>(text[i]))) {
        ++i;
    }
    if (i >= text.size()) {
        return 0;
    }

    bool negative = false;
    if (text[i] == '-') {
        negative = true;
        ++i;
    } else if (text[i] == '+') {
        ++i;
    }

    int64_t value = 0;
    while (i < text.size() && std::isdigit(static_cast<unsigned char>(text[i]))) {
        value = value * 10 + (text[i] - '0');
        ++i;
    }
    return negative ? -value : value;
}

bool equalsIgnoreCase(std::string_view lhs, std::string_view rhs) noexcept {
    if (lhs.size() != rhs.size()) {
        return false;
    }
    for (size_t i = 0; i < lhs.size(); ++i) {
        if (toLowerAscii(lhs[i]) != toLowerAscii(rhs[i])) {
            return false;
        }
    }
    return true;
}

bool startsWithIgnoreCase(std::string_view text, std::string_view prefix) noexcept {
    if (prefix.empty() || text.size() < prefix.size()) {
        return false;
    }
    for (size_t i = 0; i < prefix.size(); ++i) {
        if (toLowerAscii(text[i]) != toLowerAscii(prefix[i])) {
            return false;
        }
    }
    return true;
}

bool readLine(const char* buf, char* line, size_t lineSize) noexcept {
    if (buf == nullptr || line == nullptr || lineSize == 0) {
        return false;
    }
    char* out = line;
    for (size_t i = 0; i < lineSize; ++i) {
        const char ch = buf[i];
        if (ch == '\n') {
            if (out > line && out[-1] == '\r') {
                --out;
            }
            *out = '\0';
            return true;
        }
        if (static_cast<size_t>(out - line) + 1 < lineSize) {
            *out++ = ch;
        }
    }
    return false;
}

int32_t findCharIndex(std::string_view text, char ch) noexcept {
    const size_t pos = text.find(ch);
    return pos == std::string_view::npos ? 0 : static_cast<int32_t>(pos + 1);
}

int32_t findCharReverse(const char* ptr, char ch, int32_t maxSteps) noexcept {
    if (ptr == nullptr || maxSteps <= 0) {
        return 0;
    }
    for (int32_t i = 0; i < maxSteps; ++i) {
        if (*(ptr - i) == ch) {
            return i + 1;
        }
    }
    return 0;
}

int32_t findFirstDigit(std::string_view text) noexcept {
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] >= '0' && text[i] <= '9') {
            return static_cast<int32_t>(i);
        }
    }
    return -1;
}

void trimLeadingSpaces(std::string& text) {
    const size_t firstNonSpace = text.find_first_not_of(' ');
    if (firstNonSpace == std::string::npos) {
        text.clear();
    } else if (firstNonSpace > 0) {
        text.erase(0, firstNonSpace);
    }
}

} // namespace fluxrtc::str
