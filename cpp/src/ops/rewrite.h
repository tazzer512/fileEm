#pragma once
// Replacing a file's contents in one step (the preview saving a turned picture): the new bytes go to a hidden temp
// sibling (".fileem-<random>.part"), are size-checked and flushed, take the file's permissions, then are renamed over
// it. A failure at any point leaves the original as it was and no temp file behind.

#include <cstdint>
#include <filesystem>
#include <span>

namespace fileem::ops {

/// Replaces the contents of `file` with `bytes`. A link is followed: its target gets the new contents and the link
/// stays a link. Refused (IoError "Access denied") when the file can't be written. Throws IoError.
void rewrite_file(const std::filesystem::path& file, std::span<const std::uint8_t> bytes);

/// Tests: called after the temp file is written and flushed, before it replaces the file (a throw stands in for a
/// failure there). Null: none.
void set_rewrite_hook_for_tests(void (*hook)(const std::filesystem::path& temp));

}  // namespace fileem::ops
