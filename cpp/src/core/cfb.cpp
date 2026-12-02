#include "core/cfb.h"

#include <algorithm>
#include <cstring>

#include "core/text.h"

namespace fileem::cfb {

namespace {

constexpr std::uint32_t END_OF_CHAIN = 0xFFFFFFFE;
constexpr std::uint32_t FREE = 0xFFFFFFFF;
constexpr std::uint32_t NO_STREAM = 0xFFFFFFFF;
constexpr std::size_t HEADER = 512;

std::uint16_t u16(std::span<const std::uint8_t> d, std::size_t at) {
    return static_cast<std::uint16_t>(d[at] | d[at + 1] << 8);
}

std::uint32_t u32(std::span<const std::uint8_t> d, std::size_t at) {
    return static_cast<std::uint32_t>(d[at]) | static_cast<std::uint32_t>(d[at + 1]) << 8 |
           static_cast<std::uint32_t>(d[at + 2]) << 16 | static_cast<std::uint32_t>(d[at + 3]) << 24;
}

std::uint64_t u64(std::span<const std::uint8_t> d, std::size_t at) {
    return u32(d, at) | static_cast<std::uint64_t>(u32(d, at + 4)) << 32;
}

}  // namespace

/// UTF-16LE (no terminator) as UTF-8; unpaired surrogates become U+FFFD.
std::string utf16le_to_utf8(std::span<const std::uint8_t> d) {
    std::string out;
    for (std::size_t i = 0; i + 1 < d.size(); i += 2) {
        char32_t c = u16(d, i);
        if (c >= 0xD800 && c < 0xDC00 && i + 3 < d.size()) {
            const char32_t low = u16(d, i + 2);
            if (low >= 0xDC00 && low < 0xE000) {
                c = 0x10000 + ((c - 0xD800) << 10) + (low - 0xDC00);
                i += 2;
            } else {
                c = 0xFFFD;
            }
        } else if (c >= 0xD800 && c < 0xE000) {
            c = 0xFFFD;
        }
        text::append(out, c);
    }
    return out;
}


std::span<const std::uint8_t> File::sector(std::uint32_t id) const {
    // sector N follows the header, which takes one sector's room (512 or 4096 bytes)
    const std::size_t offset = (static_cast<std::size_t>(id) + 1) * sector_size_;
    if (offset >= data_.size()) {
        return {};
    }
    return data_.subspan(offset, std::min(sector_size_, data_.size() - offset));  // a short last sector is allowed
}

std::optional<std::vector<std::uint32_t>> File::chain(const std::vector<std::uint32_t>& table, std::uint32_t start,
                                                       std::size_t max_length) const {
    std::vector<std::uint32_t> ids;
    std::uint32_t id = start;
    while (id != END_OF_CHAIN) {
        if (id >= table.size() || ids.size() >= max_length || ids.size() >= table.size()) {
            return std::nullopt;  // out of the table, or a loop
        }
        ids.push_back(id);
        id = table[id];
    }
    return ids;
}

std::optional<File> File::open(std::span<const std::uint8_t> data) {
    static constexpr std::uint8_t magic[] = {0xD0, 0xCF, 0x11, 0xE0, 0xA1, 0xB1, 0x1A, 0xE1};
    if (data.size() < HEADER || std::memcmp(data.data(), magic, sizeof magic) != 0) {
        return std::nullopt;
    }
    File f;
    f.data_ = data;
    const std::uint16_t shift = u16(data, 30);
    const std::uint16_t mini_shift = u16(data, 32);
    if ((shift != 9 && shift != 12) || mini_shift != 6) {
        return std::nullopt;
    }
    f.sector_size_ = std::size_t{1} << shift;
    f.mini_size_ = std::size_t{1} << mini_shift;
    const std::uint32_t fat_sectors = u32(data, 44);
    const std::uint32_t first_dir = u32(data, 48);
    f.cutoff_ = u32(data, 56);
    const std::uint32_t first_mini_fat = u32(data, 60);
    const std::uint32_t mini_fat_sectors = u32(data, 64);
    std::uint32_t difat_next = u32(data, 68);
    const std::uint32_t difat_sectors = u32(data, 72);
    const std::size_t sectors_in_file = data.size() / f.sector_size_ + 1;
    if (fat_sectors > sectors_in_file || mini_fat_sectors > sectors_in_file || difat_sectors > sectors_in_file) {
        return std::nullopt;
    }

    // the FAT's sectors: 109 in the header, the rest in the DIFAT chain
    std::vector<std::uint32_t> fat_ids;
    for (std::size_t i = 0; i < 109 && fat_ids.size() < fat_sectors; ++i) {
        const std::uint32_t id = u32(data, 76 + i * 4);
        if (id == FREE) {
            break;
        }
        fat_ids.push_back(id);
    }
    const std::size_t per_sector = f.sector_size_ / 4;
    for (std::uint32_t n = 0; n < difat_sectors && fat_ids.size() < fat_sectors && difat_next != END_OF_CHAIN; ++n) {
        const auto s = f.sector(difat_next);
        if (s.size() < f.sector_size_) {
            return std::nullopt;
        }
        for (std::size_t i = 0; i + 1 < per_sector && fat_ids.size() < fat_sectors; ++i) {
            fat_ids.push_back(u32(s, i * 4));
        }
        difat_next = u32(s, (per_sector - 1) * 4);
    }
    for (const std::uint32_t id : fat_ids) {
        const auto s = f.sector(id);
        if (s.size() < f.sector_size_) {
            return std::nullopt;
        }
        for (std::size_t i = 0; i < per_sector; ++i) {
            f.fat_.push_back(u32(s, i * 4));
        }
    }

    // the directory
    const auto dir_chain = f.chain(f.fat_, first_dir, sectors_in_file);
    if (!dir_chain || dir_chain->empty()) {
        return std::nullopt;
    }
    struct Raw {
        std::uint32_t left, right, child;
    };
    std::vector<Raw> links;
    for (const std::uint32_t id : *dir_chain) {
        const auto s = f.sector(id);
        for (std::size_t at = 0; at + 128 <= s.size(); at += 128) {
            Entry e;
            const std::uint16_t name_bytes = std::min<std::uint16_t>(u16(s, at + 64), 64);
            e.name = utf16le_to_utf8(s.subspan(at, name_bytes >= 2 ? name_bytes - 2 : 0));
            const std::uint8_t type = s[at + 66];
            e.storage = type == 1 || type == 5;
            e.start = u32(s, at + 116);
            e.size = f.sector_size_ == 512 ? u32(s, at + 120) : u64(s, at + 120);  // version 3 keeps 32 bits
            if (type == 0) {
                e.name.clear();  // unused
            }
            f.entries_.push_back(std::move(e));
            links.push_back({u32(s, at + 68), u32(s, at + 72), u32(s, at + 76)});
        }
    }
    if (f.entries_.empty() || !f.entries_[0].storage) {
        return std::nullopt;
    }
    // children: each storage's child is the root of a tree of siblings (left / right)
    std::vector<bool> placed(f.entries_.size(), false);
    placed[0] = true;
    std::vector<int> storages{0};
    while (!storages.empty()) {
        const int parent = storages.back();
        storages.pop_back();
        std::vector<std::uint32_t> todo{links[static_cast<std::size_t>(parent)].child};
        while (!todo.empty()) {
            const std::uint32_t id = todo.back();
            todo.pop_back();
            if (id == NO_STREAM || id >= f.entries_.size() || placed[id]) {
                continue;  // none, out of range, or seen (a loop, or an entry in two trees)
            }
            placed[id] = true;
            f.entries_[static_cast<std::size_t>(parent)].children.push_back(static_cast<int>(id));
            todo.push_back(links[id].left);
            todo.push_back(links[id].right);
            if (f.entries_[id].storage) {
                storages.push_back(static_cast<int>(id));
            }
        }
    }

    // the mini stream (the root's data) and its FAT
    if (mini_fat_sectors > 0) {
        const auto mf = f.chain(f.fat_, first_mini_fat, mini_fat_sectors);
        if (!mf) {
            return std::nullopt;
        }
        for (const std::uint32_t id : *mf) {
            const auto s = f.sector(id);
            for (std::size_t i = 0; i + 4 <= s.size(); i += 4) {
                f.mini_fat_.push_back(u32(s, i));
            }
        }
        const Entry& root = f.entries_[0];
        if (root.size > data.size()) {
            return std::nullopt;
        }
        const auto ms = f.chain(f.fat_, root.start, sectors_in_file);
        if (!ms) {
            return std::nullopt;
        }
        for (const std::uint32_t id : *ms) {
            const auto s = f.sector(id);
            f.mini_stream_.insert(f.mini_stream_.end(), s.begin(), s.end());
        }
        f.mini_stream_.resize(std::min<std::size_t>(f.mini_stream_.size(), root.size));
    }
    return f;
}

int File::child(int storage, std::string_view name) const {
    if (storage < 0 || static_cast<std::size_t>(storage) >= entries_.size()) {
        return -1;
    }
    const std::string wanted = text::to_lower(std::string(name));
    for (const int c : entries_[static_cast<std::size_t>(storage)].children) {
        if (text::to_lower(entries_[static_cast<std::size_t>(c)].name) == wanted) {
            return c;
        }
    }
    return -1;
}

std::optional<std::vector<std::uint8_t>> File::read(int entry, std::size_t limit) const {
    if (entry <= 0 || static_cast<std::size_t>(entry) >= entries_.size() ||
        entries_[static_cast<std::size_t>(entry)].storage) {
        return std::nullopt;
    }
    const Entry& e = entries_[static_cast<std::size_t>(entry)];
    if (e.size > data_.size()) {
        return std::nullopt;  // a stream can't be bigger than the file
    }
    const std::size_t want = std::min<std::size_t>(static_cast<std::size_t>(e.size), limit);
    std::vector<std::uint8_t> out;
    if (e.size == 0) {
        return out;
    }
    const bool mini = e.size < cutoff_;
    // every step adds bytes, so even a looping chain ends once `want` bytes are read
    std::uint32_t id = e.start;
    while (out.size() < want) {
        if (mini) {
            const std::size_t at = static_cast<std::size_t>(id) * mini_size_;
            if (id >= mini_fat_.size() || at >= mini_stream_.size()) {
                return std::nullopt;
            }
            const std::size_t n = std::min({mini_size_, mini_stream_.size() - at, want - out.size()});
            out.insert(out.end(), mini_stream_.begin() + static_cast<std::ptrdiff_t>(at),
                       mini_stream_.begin() + static_cast<std::ptrdiff_t>(at + n));
            id = mini_fat_[id];
        } else {
            if (id >= fat_.size()) {
                return std::nullopt;
            }
            const auto s = sector(id);
            if (s.empty()) {
                return std::nullopt;
            }
            const std::size_t n = std::min(s.size(), want - out.size());
            out.insert(out.end(), s.begin(), s.begin() + static_cast<std::ptrdiff_t>(n));
            id = fat_[id];
        }
        if (id == END_OF_CHAIN && out.size() < want) {
            return std::nullopt;  // shorter than its size
        }
    }
    return out;
}

}  // namespace fileem::cfb
