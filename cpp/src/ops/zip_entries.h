#pragma once
// Reading single entries out of a ZIP file (minizip-ng) without unpacking it: for previews of ZIP-based formats
// (3MF). Bounded: an entry is never read past `limit` bytes, whatever its header claims (zip bombs).

#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <stop_token>
#include <string>
#include <vector>

namespace fileem::ops::zip_entries {

/// The entries' names (files only), at most `max_entries`; nullopt when the file isn't a readable ZIP.
std::optional<std::vector<std::string>> names(const std::filesystem::path& zip, std::size_t max_entries = 100000);

/// The bytes of the entry called `name` (compared without case), at most `limit` of them. nullopt when the ZIP or the
/// entry can't be read, or the entry is bigger than `limit`.
std::optional<std::vector<std::uint8_t>> read(const std::filesystem::path& zip, const std::string& name,
                                              std::size_t limit);

/// Every entry whose name `wanted` accepts, by name, read in one walk through the ZIP. An entry that is damaged,
/// encrypted, bigger than `limit`, or doesn't fit in `total` with the ones before it is left out. nullopt when the
/// file isn't a readable ZIP.
std::optional<std::map<std::string, std::vector<std::uint8_t>>> read_all(
    const std::filesystem::path& zip, const std::function<bool(const std::string&)>& wanted, std::size_t limit,
    std::size_t total, const std::stop_token& stop = {});

}  // namespace fileem::ops::zip_entries
