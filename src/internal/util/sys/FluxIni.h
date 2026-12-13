//
// Copyright (c) 2026 Jiang Mengliang
// Created on 2026-12-13
//
#pragma once

#include <internal/util/fluxavinfo.h>

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>

namespace fluxrtc {

/// Minimal INI configuration reader.
///
/// The file is parsed once on load() into an in-memory section/key table;
/// subsequent lookups never touch the file system again.
/// Supported syntax: "[section]", "key = value", comments starting with ';' or '#'.
class IniFile {
public:
    IniFile() = default;
    explicit IniFile(std::string path);

    /// Resolves @p fileName relative to the current working directory.
    [[nodiscard]] static IniFile fromWorkingDirectory(std::string_view fileName);

    /// Parses the file. Returns false if it cannot be opened.
    bool load();

    /// Parses INI text directly (useful for tests and embedded defaults).
    void loadFromString(std::string_view text);

    [[nodiscard]] const std::string& path() const noexcept { return path_; }
    [[nodiscard]] bool isLoaded() const noexcept { return loaded_; }

    [[nodiscard]] std::optional<std::string> find(std::string_view section, std::string_view key) const;
    [[nodiscard]] std::string readString(std::string_view section, std::string_view key,
                                         std::string_view defaultValue = {}) const;
    [[nodiscard]] int32_t readInt(std::string_view section, std::string_view key, int32_t defaultValue) const;

    /// Copies a string value into a fixed-size C buffer (always null-terminated).
    void readStringInto(std::string_view section, std::string_view key, char* dst, size_t dstSize,
                        std::string_view defaultValue = {}) const;

    void loadAudio(FluxAudioInfo& audio) const;
    void loadVideo(FluxVideoInfo& video) const;
    void loadSys(FluxSysInfo& sys) const;
    void loadEnc(FluxVideoEncInfo& enc) const;
    void loadRtc(FluxRtcInfo& rtc) const;
    void loadAvInfo(FluxAVInfo& avinfo) const;

private:
    using Section = std::map<std::string, std::string, std::less<>>;

    std::string path_;
    std::map<std::string, Section, std::less<>> sections_;
    bool loaded_{false};
};

} // namespace fluxrtc
