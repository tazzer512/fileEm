#pragma once
// Cut / copy / paste of files through the OS clipboard (port of ops/FileClipboard). The formats are
// plain functions over (mime type -> bytes) maps, so every platform's encoding is tested without a
// clipboard; ClipboardBackend is the seam to the real one (QtClipboard) or to MemoryClipboard.
//
// Linux file managers exchange `x-special/gnome-copied-files` ("copy" or "cut", then one URI per
// line; Nautilus, Nemo, Caja, Thunar), `text/uri-list` and, for Dolphin, the KDE cut marker
// `application/x-kde-cutselection` ("1" = cut). Windows: a CF_HDROP file list (Qt makes it from
// `text/uri-list`) plus `Preferred DropEffect` (2 = move, 5 = copy|link).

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
/// Qt's spelling of a registered Windows clipboard format.
inline constexpr const char* kDropEffect = "application/x-qt-windows-mime;value=\"Preferred DropEffect\"";

/// Files on the clipboard, and whether they were cut (a paste moves them).
struct ClipFiles {
    std::vector<std::filesystem::path> paths;
    bool cut = false;
    bool operator==(const ClipFiles&) const = default;
};

/// mime type -> bytes.
using Formats = std::map<std::string, std::string>;

/// Everything we put on the clipboard for `paths`. Paths are given as UTF-8 / raw bytes.
Formats encode(const std::vector<std::string>& paths, bool cut, Os os);
Formats encode(const std::vector<std::filesystem::path>& paths, bool cut, Os os = current_os());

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
std::string gnome_payload(const std::vector<std::string>& paths, bool cut, Os os);
/// nullopt when the first line is not copy/cut or there is no file.
std::optional<DecodedFiles> parse_gnome(const std::string& text, Os os);
/// One URI per line, CRLF separated (RFC 2483).
std::string uri_list(const std::vector<std::string>& paths, Os os);
/// The file URIs of a text/uri-list (comments, blank lines and other URIs are skipped).
std::vector<std::string> parse_uri_list(const std::string& text, Os os);
/// The paths as text, one per line (the platform's line ending).
std::string paths_text(const std::vector<std::string>& paths, Os os);
/// The 4 bytes of `Preferred DropEffect`: 2 (move) when cut, else 5 (copy|link).
std::string drop_effect(bool cut);
/// Whether a `Preferred DropEffect` value asks for a move.
bool drop_effect_is_move(const std::string& bytes);

}  // namespace fileem::platform::clipboard
