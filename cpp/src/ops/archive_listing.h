#pragma once
// An archive's entries for the preview (asked for 2026-12-08), without unpacking anything: ZIP through
// minizip-ng, 7z and RAR (with their volumes, as Extract reads them) and tar (plain, .tar.gz / .tgz, .tar.bz2,
// .tar.xz) through libarchive. Only headers are read; names are decoded as Extract decodes them.

#include "core/archive_tree.h"

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

namespace fileem::ops::archive_listing {

/// The most entries a listing reads; past it the listing is `truncated`.
inline constexpr std::size_t MAX_ENTRIES = 50000;

/// Whether the preview lists `file_name` (case ignored): what Extract handles (.zip, .7z, .rar, .r00 …) and .jar,
/// .tar, .tgz, .tbz, .tbz2, .txz, .tar.gz, .tar.bz2, .tar.xz.
bool listable(std::string_view file_name);

/// The archive's entries. Throws std::runtime_error with the reason when it can't be read (an encrypted 7z's names,
/// a damaged archive); stops early (truncated) when `stop` is requested.
archive_tree::Listing list(const std::filesystem::path& archive, std::size_t max_entries, const std::stop_token& stop);

/// The bytes of the entry stored as `entry` (the name a listing gives, archive_tree::Node::entry), for previewing a
/// file inside the archive (asked for 2026-12-11). Bounded: nullopt when the entry holds more than `limit` bytes,
/// whatever its header says. Throws std::runtime_error with the reason when the archive or the entry can't be read
/// (missing, damaged, encrypted, a link or a folder); stops reading (throws) when `stop` is requested, also while it
/// unpacks what a solid archive holds before the entry (which can be all of it). `bytes_read` (may be null) counts what
/// was read of a 7z, RAR or tar archive so far.
std::optional<std::vector<std::uint8_t>> read_entry(const std::filesystem::path& archive, const std::string& entry,
                                                    std::size_t limit, const std::stop_token& stop,
                                                    std::atomic<std::uint64_t>* bytes_read = nullptr);

}  // namespace fileem::ops::archive_listing
