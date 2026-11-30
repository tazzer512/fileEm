#pragma once
// Names and paths: display names, free names, name validation, wildcard matching, "inside".
// Paths are std::filesystem::path; names handed to the UI are UTF-8 std::string (raw bytes of
// non-UTF-8 Linux names are kept as they are).

#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>

namespace fileem::fs_util {

/// The path as UTF-8 (a lossless copy of the bytes on Linux, UTF-16 to UTF-8 on Windows, U+FFFD for an unpaired
/// surrogate). Never throws.
std::string to_utf8(const std::filesystem::path& p);
/// The inverse of to_utf8; on Windows bytes that are not UTF-8 become U+FFFD. Never throws.
std::filesystem::path from_utf8(std::string_view s);

/// The last name of `p`; a root ("/", "C:\") has none and shows its whole path. A trailing
/// separator is ignored.
std::string display_name(const std::filesystem::path& p);

/// Linux: a leading dot. Windows: the hidden attribute.
bool is_hidden(const std::filesystem::path& p);

/// Windows directory junctions / mount points (reparse tag IO_REPARSE_TAG_MOUNT_POINT; not symlinks, OneDrive
/// placeholders or other reparse points): recursive operations must not descend into them. Always false elsewhere.
bool is_junction(const std::filesystem::path& p);

/// True when `target` equals `folder` or lies somewhere below it. Compares whole path parts after
/// making both absolute and normalizing ".."; case-insensitive on Windows.
bool is_same_or_inside(const std::filesystem::path& target, const std::filesystem::path& folder);

/// A free sibling name: "name (2).ext", "name (3).ext" ... or, with `copy_suffix`,
/// "name - Copy.ext", "name - Copy (2).ext" ... (folders and dot files are not split at a dot).
std::filesystem::path unique_name(const std::filesystem::path& wanted, bool copy_suffix);

/// An error message, or nullopt when `name` is a valid file name. `windows_rules` adds the checks
/// Windows makes (reserved characters and device names, trailing dot or space, control characters);
/// the one-argument version uses the rules of the OS we run on.
std::optional<std::string> validate_name(std::string_view name);
std::optional<std::string> validate_name(std::string_view name, bool windows_rules);

/// Filter text to a name matcher: blank matches everything, plain text matches as "contains"
/// ignoring case, `*` and `?` act as wildcards over the whole name, anything else is literal.
using NameMatcher = std::function<bool(std::string_view)>;
NameMatcher name_matcher(std::string_view filter);

}  // namespace fileem::fs_util
