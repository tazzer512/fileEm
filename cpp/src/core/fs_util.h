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

/// The path as UTF-8 (a lossless copy of the bytes: a name that isn't valid UTF-8 keeps its bytes). Never throws.
std::string to_utf8(const std::filesystem::path& p);
/// The inverse of to_utf8. Never throws.
std::filesystem::path from_utf8(std::string_view s);

/// The last name of `p`; the root ("/") has none and shows its whole path. A trailing
/// separator is ignored.
std::string display_name(const std::filesystem::path& p);

/// Whether `p` (links followed) is a regular file; false when it can't be told. For readers of any file a user can pick:
/// opening a pipe waits for its writer, forever.
bool is_regular_file(const std::filesystem::path& p) noexcept;

/// Throws std::runtime_error with the reason when `p` isn't a regular file, or can't be looked at.
void require_regular_file(const std::filesystem::path& p);

/// A leading dot.
bool is_hidden(const std::filesystem::path& p);

/// True when `target` equals `folder` or lies somewhere below it. Compares whole path parts after
/// making both absolute and normalizing "..".
bool is_same_or_inside(const std::filesystem::path& target, const std::filesystem::path& folder);

/// A free sibling name: "name (2).ext", "name (3).ext" ... or, with `copy_suffix`,
/// "name - Copy.ext", "name - Copy (2).ext" ... (folders and dot files are not split at a dot).
std::filesystem::path unique_name(const std::filesystem::path& wanted, bool copy_suffix);

/// An error message, or nullopt when `name` is a valid file name (not blank, "." or "..", no "/" or NUL).
std::optional<std::string> validate_name(std::string_view name);

/// Filter text to a name matcher: blank matches everything, plain text matches as "contains"
/// ignoring case, `*` and `?` act as wildcards over the whole name, anything else is literal.
using NameMatcher = std::function<bool(std::string_view)>;
NameMatcher name_matcher(std::string_view filter);

}  // namespace fileem::fs_util
