//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#include <internal/util/sys/FluxFile.h>

#include <cstdio>
#include <filesystem>

namespace fluxrtc::fs {

std::string currentPath() {
    std::error_code ec;
    const auto cwd = std::filesystem::current_path(ec);
    return ec ? std::string{} : cwd.string();
}

std::string libPath() {
    const std::string cwd = currentPath();
    return cwd.empty() ? std::string{} : (cwd + "/lib");
}

int32_t getCurrentPath(char* path, size_t maxLen) {
    if (path == nullptr || maxLen == 0) {
        return 1;
    }
    const std::string cwd = currentPath();
    if (cwd.empty()) {
        return 1;
    }
    std::snprintf(path, maxLen, "%s", cwd.c_str());
    return Flux_Ok;
}

int32_t getLibPath(char* path, size_t maxLen) {
    if (path == nullptr || maxLen == 0) {
        return 1;
    }
    const std::string dir = libPath();
    if (dir.empty()) {
        return 1;
    }
    std::snprintf(path, maxLen, "%s", dir.c_str());
    return Flux_Ok;
}

int32_t getCaFilePaths(char* pem, size_t pemMaxLen, char* key, size_t keyMaxLen) {
    if (pem == nullptr || key == nullptr || pemMaxLen == 0 || keyMaxLen == 0) {
        return 1;
    }
    const std::string dir = libPath();
    if (dir.empty()) {
        return 1;
    }
    std::snprintf(pem, pemMaxLen, "%s/client.pem", dir.c_str());
    std::snprintf(key, keyMaxLen, "%s/client.key", dir.c_str());
    return Flux_Ok;
}

} // namespace fluxrtc::fs
