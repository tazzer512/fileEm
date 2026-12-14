#pragma once
// An archive's contents for the preview (asked for 2026-12-08): the entries an archive lists (read by
// ops::archive_listing) as a folder tree in text: folders first, then files, natural order, each with its size and
// date. Folders the entries only imply ("a/b/c.txt" without "a/") are shown too. Toolkit-free; nothing recurses per
// folder level.

#include "core/formats.h"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace fileem::archive_tree {

struct Item {
    std::string path;                    // as stored, UTF-8; '\' counts as '/'
    bool directory = false;
    std::optional<std::int64_t> size;    // unpacked bytes, when the archive says
    std::optional<FileTime> modified;
    bool link = false;                   // a symbolic link (extracting leaves it out)
    bool encrypted = false;
};

struct Listing {
    std::string format;  // "ZIP", "7z", "RAR", "tar"
    std::vector<Item> items;
    bool truncated = false;  // more entries than were read
};

/// One row of the archive's tree: an entry, or a folder only implied by the names below it.
struct Node {
    std::string name;
    /// Its folders and name joined by '/' ("docs/readme.txt"): what extracting it takes.
    std::string path;
    /// The name stored in the archive, to read the entry by; empty for a folder only implied.
    std::string entry;
    bool directory = false;
    std::optional<std::int64_t> size;
    std::optional<FileTime> modified;
    bool link = false;
    bool encrypted = false;
    std::size_t parent = 0;
    /// Folders first, then files, in natural order.
    std::vector<std::size_t> children;
};

struct Tree {
    /// nodes[0] is the archive itself (no name), the parent of the top-level rows.
    std::vector<Node> nodes;
    std::size_t files = 0;
    std::size_t folders = 0;
    /// "ZIP archive · 3 files, 1 folder · 1.20 KB", with "(only the first N entries)" when truncated.
    std::string summary;
};

/// The listing as a tree (no recursion per folder level).
Tree build(const Listing& listing);

/// The listing as text: a summary line ("ZIP archive · 3 files, 1 folder · 1.20 KB"), an empty line, then the tree,
/// two spaces of indent per level, folders ending in "/", sizes and dates in columns (aligned in a fixed-width font).
std::string to_text(const Listing& listing);

}  // namespace fileem::archive_tree
