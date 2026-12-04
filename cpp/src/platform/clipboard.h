#pragma once
// Cut / copy / paste of files through the OS clipboard (port of ops/FileClipboard). The formats are
// plain functions over (mime type -> bytes) maps, so every platform's encoding is tested without a
// clipboard; ClipboardBackend is the seam to the real one (QtClipboard) or to MemoryClipboard.
//
// Linux file managers exchange `x-special/gnome-copied-files` ("copy" or "cut", then one URI per
// line; Nautilus, Nemo, Caja, Thunar), `text/uri-list` and, for Dolphin, the KDE cut marker
// `application/x-kde-cutselection` ("1" = cut).

#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "platform/uri.h"

namespace fileem::platform::clipboard {

inline constexpr const char* kGnomeFiles = "x-special/gnome-copied-files";
inline constexpr const char* kUriList = "text/uri-list";
inline constexpr const char* kKdeCut = "application/x-kde-cutselection";
inline constexpr const char* kText = "text/plain";

/// Files on the clipboard, and whether they were cut (a paste moves them).
struct ClipFiles {
    std::vector<std::filesystem::path> paths;
    bool cut = false;
    bool operator==(const ClipFiles&) const = default;
};

/// mime type -> bytes.
using Formats = std::map<std::string, std::string>;

/// Everything we put on the clipboard for `paths`. Paths are given as UTF-8 / raw bytes.
Formats encode(const std::vector<std::string>& paths, bool cut);
Formats encode(const std::vector<std::filesystem::path>& paths, bool cut);

/// The files in what another program (or we) put on the clipboard; nullopt when there are none.
/// Paths come back as UTF-8 / raw-byte strings in the syntax of `os`.
struct DecodedFiles {
    std::vector<std::string> paths;
    bool cut = false;
};
std::optional<DecodedFiles> decode_native(const Formats& formats, Os os);
std::optional<ClipFiles> decode(const Formats& formats, Os os = current_os());

// ---- the pieces ----

/// "copy\nfile:///a\nfile:///b" (or "cut"): no trailing newline.
std::string gnome_payload(const std::vector<std::string>& paths, bool cut);
/// nullopt when the first line is not copy/cut or there is no file.
std::optional<DecodedFiles> parse_gnome(const std::string& text);
/// One URI per line, CRLF separated (RFC 2483).
std::string uri_list(const std::vector<std::string>& paths);
/// The file URIs of a text/uri-list (comments, blank lines and other URIs are skipped).
std::vector<std::string> parse_uri_list(const std::string& text);
/// The paths as text, one per line.
std::string paths_text(const std::vector<std::string>& paths);

}  // namespace fileem::platform::clipboard
