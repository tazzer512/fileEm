#pragma once
// Reading a folder into rows, and the file list's order.

#include <filesystem>
#include <optional>
#include <stop_token>
#include <string>
#include <system_error>
#include <vector>

#include "core/file_entry.h"

namespace fileem::listing {

struct Result {
    std::vector<FileEntry> entries;
    std::error_code error;   // the folder could not be read
    bool cancelled = false;  // stopped early through the stop token; `entries` is then incomplete
};

/// Reads every entry of `dir` (hidden ones too; the view filters them) with one attribute call
/// each. Stops early once `cancel` is requested, so a stale listing ends quickly.
Result list(const std::filesystem::path& dir, std::stop_token cancel = {});

/// Only the subfolders of `dir` (links to folders count), naturally sorted: the tree's children.
Result subfolders(const std::filesystem::path& dir, bool show_hidden, std::stop_token cancel = {});

/// The sortable columns of the Details view.
enum class SortKey { Name, Size, Type, Modified, Created, Extension };

constexpr SortKey kSortKeys[] = {SortKey::Name,     SortKey::Size,    SortKey::Type,
                                 SortKey::Modified, SortKey::Created, SortKey::Extension};

/// The column id as the session stores it ("name", "size", ...).
const char* id(SortKey key);
std::optional<SortKey> from_id(const std::string& id);
/// The menu title ("Date modified", ...).
const char* title(SortKey key);

/// Folders first, then the chosen column, then the natural name order (also the tie-breaker).
/// `ascending` flips the column and name order, never folders-first. Negative, zero, positive.
int compare(const FileEntry& a, const FileEntry& b, SortKey key, bool ascending);

/// compare() < 0, for std::sort.
bool less(const FileEntry& a, const FileEntry& b, SortKey key, bool ascending);

}  // namespace fileem::listing
