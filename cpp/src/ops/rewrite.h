#pragma once
// Replacing a file's contents in one step (the preview saving a turned picture), and writing a new file the same way: the new bytes go to a hidden temp
// sibling (".fileem-<random>.part"), are size-checked and flushed, take the file's permissions, then are renamed over
// it. A failure at any point leaves the original as it was and no temp file behind.

#include <cstdint>
#include <filesystem>
#include <span>
#include <string_view>

namespace fileem::ops {

/// Replaces the contents of `file` with `bytes`. A link is followed: its target gets the new contents and the link
/// stays a link. Refused (IoError "Access denied") when the file can't be written. Throws IoError.
void rewrite_file(const std::filesystem::path& file, std::span<const std::uint8_t> bytes);

/// Writes `bytes` as a new file in `dir` called `wanted`, or "wanted (2)" ... when that name is taken (the preview
/// saving a video's frame), and returns its path. The file appears complete or not at all (temp sibling, flushed,
/// renamed without replacing); nothing that exists is ever replaced. Throws IoError.
std::filesystem::path write_new_file(const std::filesystem::path& dir, std::string_view wanted,
                                     std::span<const std::uint8_t> bytes);

/// Tests: called after the temp file is written and flushed, before it replaces the file (a throw stands in for a
/// failure there). Null: none.
void set_rewrite_hook_for_tests(void (*hook)(const std::filesystem::path& temp));

}  // namespace fileem::ops
