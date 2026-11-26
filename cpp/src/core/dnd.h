#pragma once
// The drag and drop rules the file list and the folder tree share (port of ui/Dnd's canDrop): which
// dragged files may be dropped into a folder. Toolkit-free.

#include <filesystem>
#include <vector>

namespace fileem::dnd {

/// A dropped path as the rest of the app wants it: lexically normal, without a trailing separator
/// (`file:///x/dir/` names the folder `/x/dir`).
std::filesystem::path clean(const std::filesystem::path& p);

/// Whether `files` may be dropped into `target`: not when the target is one of them or inside one
/// (a folder into itself), and not when they all are in the target already (nothing would change).
/// No files or no target: no.
bool can_drop(const std::vector<std::filesystem::path>& files, const std::filesystem::path& target);

}  // namespace fileem::dnd
