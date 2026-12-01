#pragma once
// Which OS we run on, and the folders that depend on it.

#include <filesystem>
#include <string>
#include <string_view>

namespace fileem::os {

constexpr bool is_windows() {
#ifdef _WIN32
    return true;
#else
    return false;
#endif
}

constexpr bool is_linux() {
#if defined(__linux__)
    return true;
#else
    return false;
#endif
}

constexpr bool is_mac() {
#if defined(__APPLE__)
    return true;
#else
    return false;
#endif
}

/// True where file attributes are POSIX modes (Linux): the "drwxr-xr-x  owner" attribute string.
constexpr bool is_posix() {
    return !is_windows();
}

/// Whether `program` is an executable file in one of the PATH folders.
bool on_path(std::string_view program);

std::filesystem::path home();

/// Where the session and other settings live: `FILEEM_CONFIG_DIR` when set (tests), else
/// `%APPDATA%\fileEm` on Windows, `~/Library/Application Support/fileEm` on macOS and `$XDG_CONFIG_HOME/fileem` (default `~/.config/fileem`) elsewhere.
std::filesystem::path config_dir();

/// An environment variable, empty when unset.
std::string env(const char* name);

}  // namespace fileem::os
