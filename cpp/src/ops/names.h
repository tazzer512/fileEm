#pragma once
// Renaming and creating single items (F2, F7 ...): quick enough for the UI thread, and never
// replacing anything that exists (port of the rename / createIn code of MainWindow).

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace fileem::ops::names {

/// Why `name` can't be used for a new item in `dir` (or for renaming `current` to it there), or
/// nullopt. Renaming to the same name, or a case-only change of a name on a case-insensitive drive,
/// is fine.
std::optional<std::string> name_problem(const std::filesystem::path& dir, std::string_view name,
                                        const std::optional<std::filesystem::path>& current = std::nullopt);

/// Renames `src` to `new_name` (trimmed) in the same folder and returns the new path. Never replaces
/// an existing item (IoError "Already exists"); a case-only change on a case-insensitive drive goes
/// through a temporary name. Throws IoError.
std::filesystem::path rename(const std::filesystem::path& src, std::string_view new_name);

/// The name proposed for a new item: `wanted` or "wanted (2)" ... (the first one free in `dir`).
std::string suggest_name(const std::filesystem::path& dir, std::string_view wanted);

/// Creates a new folder / empty file called `name` (trimmed) in `dir`; fails when the name is taken.
std::filesystem::path create_folder(const std::filesystem::path& dir, std::string_view name);
std::filesystem::path create_file(const std::filesystem::path& dir, std::string_view name);

}  // namespace fileem::ops::names
