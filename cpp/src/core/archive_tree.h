#pragma once
// An archive's contents for the preview (C++ only, asked for 2026-12-08): the entries an archive lists (read by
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

/// The listing as text: a summary line ("ZIP archive · 3 files, 1 folder · 1.20 KB"), an empty line, then the tree,
/// two spaces of indent per level, folders ending in "/", sizes and dates in columns (aligned in a fixed-width font).
std::string to_text(const Listing& listing);

}  // namespace fileem::archive_tree
