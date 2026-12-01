#pragma once
// file:// URIs for paths (shell "show in file manager", the clipboard formats). Paths are handled as
// UTF-8 / raw bytes: a Linux name that is not valid UTF-8 survives as percent-encoded bytes.

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace fileem::platform {

/// Which OS a string or command is for. The clipboard code runs for all of them on every OS so that the
/// Windows formats can be tested on Linux. macOS paths have Linux's syntax; Mac differs in the programs
/// the shell starts and in the clipboard formats it reads first (Finder offers no GNOME list).
enum class Os { Linux, Windows, Mac };

constexpr Os current_os() {
#if defined(_WIN32)
    return Os::Windows;
#elif defined(__APPLE__)
    return Os::Mac;
#else
    return Os::Linux;
#endif
}

/// `file:///home/u/My%20Files` (RFC 3986: unreserved characters and `/` stay as they are, everything
/// else is percent-encoded byte by byte). Windows: `C:\a b\c` -> `file:///C:/a%20b/c`, a UNC path
/// `\\srv\share\x` -> `file://srv/share/x`. `native` is the path in the syntax of `os`.
std::string file_uri(std::string_view native, Os os);
std::string file_uri(const std::filesystem::path& p);

/// The native path text of a `file://` URI (with or without a host part), nullopt for other URIs.
/// A cut-off escape (`%2` at the end) stays literal.
std::optional<std::string> native_from_uri(std::string_view uri, Os os);
std::optional<std::filesystem::path> path_from_uri(std::string_view uri);

}  // namespace fileem::platform
