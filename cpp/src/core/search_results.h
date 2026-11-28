#pragma once
// What a search window shows, without the toolkit (the toolkit-free half of SearchWindow): the cap, the Folder column,
// the status texts and the order of the result columns. No Qt.

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>

#include "core/file_entry.h"

namespace fileem::search_results {

/// More results than anyone reads; stops a pattern like "*" on a whole disk.
inline constexpr std::size_t kMaxResults = 50000;

/// The result columns in the order the window shows them.
enum class Column { Name, Folder, Size, Type, Modified };
inline constexpr int kColumnCount = 5;

/// The header's title.
const char* title(Column column);
/// The width the column starts with.
int default_width(Column column);

/// The result's folder, relative to where the search started: "." for that folder itself; a parent outside `root` is
/// shown whole; empty for a path without a parent.
std::string folder_of(const std::filesystem::path& root, const std::filesystem::path& result);

/// `a` sorts before `b` in `column` (ascending). Names and types in natural order, folders by their text, sizes with
/// folders (no size) first, dates by time (no date first).
bool less(Column column, const std::filesystem::path& root, const FileEntry& a, const FileEntry& b);

/// "3 items found in 2 folders" (Formats.count for both numbers).
std::string summary(std::size_t results, std::int64_t folders);
/// "Searching...   <summary>" while a search runs.
std::string searching(const std::string& summary);
/// "Stopped.   <summary>" after Stop or Escape.
std::string stopped(const std::string& summary);
/// The status of a search that ended: the summary, led by the cap's note when it stopped there, with the seconds it took
/// (when over zero) and the folders that could not be read.
std::string finished(const std::string& summary, bool complete, std::size_t results, std::int64_t seconds,
                     std::int64_t unreadable);
/// "3 items removed   .   5 left" after deleted results left the list.
std::string removed(std::size_t gone, std::size_t left);
/// "Cannot search <root>: <message>".
std::string failed(const std::filesystem::path& root, const std::string& message);

}  // namespace fileem::search_results
