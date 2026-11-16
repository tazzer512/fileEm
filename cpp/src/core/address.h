#pragma once
// The address bar's logic (port of AddressBar's non-widget parts): the breadcrumb segments of a
// path and turning typed text into a path. No file system access: whether the path exists is the
// navigation's business, and it asks in a background job.

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace fileem::address {

struct Crumb {
    std::string label;  // UTF-8; "C:" for a Windows drive, empty for "/"
    std::filesystem::path path;
    bool drive = false;  // the root of a file system (drawn as a drive)
};

/// Absolute, without "." and ".." parts and without a trailing separator (no file system access).
std::filesystem::path normalize(const std::filesystem::path& p);

/// One crumb per folder from the root down to `p`.
std::vector<Crumb> crumbs(const std::filesystem::path& p);

/// Typed text to a path: "~" and "~/..." are in the home folder, a relative path starts at
/// `current`, "." and ".." are resolved, a trailing separator is dropped. nullopt for blank text.
std::optional<std::filesystem::path> resolve(std::string_view text, const std::optional<std::filesystem::path>& current,
                                             const std::filesystem::path& home);

}  // namespace fileem::address
