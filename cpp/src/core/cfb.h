#pragma once
// A reader for OLE compound files (Microsoft's "Compound File Binary" format: Outlook .msg, old Office files): a
// little file system of storages (folders) and streams (files) inside one file. Toolkit-free and made for untrusted
// input: every chain, count and size is checked against the file, loops end, nothing is allocated past the file's size.

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace fileem::cfb {

/// UTF-16LE text (no terminator) as UTF-8; unpaired surrogates become U+FFFD.
std::string utf16le_to_utf8(std::span<const std::uint8_t> data);

struct Entry {
    std::string name;  // UTF-8
    bool storage = false;
    std::uint32_t start = 0;
    std::uint64_t size = 0;
    std::vector<int> children;  // indexes into File::entries (storages only)
};

class File {
public:
    /// The compound file in `data` (which must outlive the File); nullopt when it isn't one or is damaged beyond use.
    static std::optional<File> open(std::span<const std::uint8_t> data);

    /// Entry 0 is the root storage.
    const std::vector<Entry>& entries() const { return entries_; }
    /// The child of `storage` called `name` (compared without case, like the format does), or -1.
    int child(int storage, std::string_view name) const;
    /// A stream's bytes, at most `limit` of them; nullopt when its sectors can't be followed.
    std::optional<std::vector<std::uint8_t>> read(int entry, std::size_t limit = SIZE_MAX) const;

private:
    std::optional<std::vector<std::uint32_t>> chain(const std::vector<std::uint32_t>& table, std::uint32_t start,
                                                    std::size_t max_length) const;
    std::span<const std::uint8_t> sector(std::uint32_t id) const;

    std::span<const std::uint8_t> data_;
    std::size_t sector_size_ = 512;
    std::size_t mini_size_ = 64;
    std::uint32_t cutoff_ = 4096;
    std::vector<std::uint32_t> fat_;
    std::vector<std::uint32_t> mini_fat_;
    std::vector<std::uint8_t> mini_stream_;
    std::vector<Entry> entries_;
};

}  // namespace fileem::cfb
