#include "img/raw.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <set>

#include "core/image_extensions.h"
#include "img/image.h"

namespace fileem::img::raw {

namespace {

/// Embedded JPEGs bigger than this are not believed (damaged offsets).
constexpr std::uint64_t MAX_JPEG = 64ull << 20;
constexpr std::size_t MAX_IFDS = 64;
constexpr std::size_t MAX_ENTRIES = 1000;
constexpr std::array<std::uint8_t, 16> CR3_PREVIEW_UUID = {0xea, 0xf4, 0x2b, 0x5e, 0x1c, 0x98, 0x4b, 0x88,
                                                           0xb9, 0xfb, 0xb7, 0xdc, 0x40, 0x6e, 0x4d, 0x16};
constexpr std::array<std::uint8_t, 16> CR3_CANON_UUID = {0x85, 0xc0, 0xb6, 0x87, 0x82, 0x0f, 0x11, 0xe0,
                                                         0x81, 0x11, 0xf4, 0xce, 0x46, 0x2b, 0x6a, 0x48};

struct Candidate {
    std::uint64_t offset = 0;
    std::uint64_t length = 0;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::uint64_t pixels() const { return static_cast<std::uint64_t>(width) * height; }
};

bool starts_with(const std::vector<std::uint8_t>& v, std::size_t at, std::string_view s) {
    return v.size() >= at + s.size() && std::memcmp(v.data() + at, s.data(), s.size()) == 0;
}

/// Width and height from a JPEG's frame header, or nullopt when it isn't a JPEG or uses a coding
/// decoders don't support (lossless, hierarchical, arithmetic).
std::optional<std::pair<std::uint32_t, std::uint32_t>> jpeg_size(Source& src, std::uint64_t start, std::uint64_t end) {
    const auto soi = src.bytes(start, 2);
    if (soi[0] != 0xff || soi[1] != 0xd8) {
        return std::nullopt;
    }
    std::uint64_t pos = start + 2;
    for (int i = 0; i < 1000; ++i) {
        if (pos + 4 > end) {
            break;
        }
        const auto m = src.bytes(pos, 4);
        if (m[0] != 0xff) {
            return std::nullopt;
        }
        const std::uint8_t marker = m[1];
        if (marker == 0xff) {
            pos += 1;  // fill byte
            continue;
        }
        if (marker == 0x01 || (marker >= 0xd0 && marker <= 0xd7)) {
            pos += 2;
            continue;
        }
        const std::uint64_t len = be16(&m[2]);
        if (marker >= 0xc0 && marker <= 0xcf && marker != 0xc4 && marker != 0xc8 && marker != 0xcc) {
            if (marker > 0xc2) {
                return std::nullopt;
            }
            const auto sof = src.bytes(pos + 5, 4);
            const std::uint32_t h = be16(&sof[0]);
            const std::uint32_t w = be16(&sof[2]);
            if (w > 0 && h > 0) {
                return std::make_pair(w, h);
            }
            return std::nullopt;
        }
        if (marker == 0xda || marker == 0xd9 || len < 2) {
            return std::nullopt;  // image data or the end before any frame header
        }
        pos += 2 + len;
    }
    return std::nullopt;
}

/// Adds the JPEG at `offset` when it is one a normal decoder shows (baseline/progressive).
void add_jpeg(Source& src, std::uint64_t offset, std::uint64_t length, std::vector<Candidate>& found) {
    if (offset == 0 || length < 4 || length > MAX_JPEG || offset > src.size() || length > src.size() - offset) {
        return;
    }
    for (const auto& c : found) {
        if (c.offset == offset) {
            return;
        }
    }
    // cut off or damaged: not a usable preview
    try {
        if (const auto size = jpeg_size(src, offset, offset + length)) {
            found.push_back({offset, length, size->first, size->second});
        }
    } catch (const Error&) {
    }
}

std::optional<Candidate> choose(const std::vector<Candidate>& found, std::uint32_t min_side) {
    const Candidate* best = nullptr;
    for (const auto& c : found) {
        if (std::max(c.width, c.height) >= min_side && (best == nullptr || c.pixels() < best->pixels())) {
            best = &c;
        }
    }
    if (best == nullptr) {
        for (const auto& c : found) {
            if (best == nullptr || c.pixels() >= best->pixels()) {
                best = &c;  // max_by_key keeps the last of equals
            }
        }
    }
    if (best == nullptr) {
        return std::nullopt;
    }
    return *best;
}

// ---- TIFF ----

/// An IFD entry; values that don't fit in its 4 bytes live at an offset.
struct Entry {
    std::uint16_t tag = 0;
    std::uint16_t kind = 0;
    std::uint64_t count = 0;
    std::array<std::uint8_t, 4> raw{};
};

/// A TIFF structure at `base` (offsets in it are relative to base).
class Tiff {
public:
    /// Reads the header: II/MM, then 42 (or ORF's and RW2's own magic numbers).
    static std::optional<Tiff> open(Source& src, std::uint64_t base) {
        if (src.size() < base + 8 || base > src.size()) {
            return std::nullopt;
        }
        const auto h = src.bytes(base, 8);
        Tiff t;
        t.base_ = base;
        if (h[0] == 'I' && h[1] == 'I') {
            t.big_ = false;
        } else if (h[0] == 'M' && h[1] == 'M') {
            t.big_ = true;
        } else {
            return std::nullopt;
        }
        const unsigned magic = t.u16(&h[2]);
        if (magic != 42 && magic != 0x4f52 && magic != 0x5352 && magic != 0x55) {
            return std::nullopt;
        }
        t.first_ifd_ = t.u32(&h[4]);
        return t;
    }

    int orientation(Source& src) const {
        for (const auto& e : ifd(src, first_ifd_)) {
            if (e.tag == 0x112) {
                return static_cast<int>(std::min<std::uint64_t>(first(src, e), 255));
            }
        }
        return 0;
    }

    /// Adds every embedded JPEG; returns IFD0's orientation (0: none).
    int collect(Source& src, std::vector<Candidate>& found) const {
        int orientation = 0;
        std::set<std::uint64_t> seen;
        std::vector<std::uint64_t> todo = {first_ifd_};
        bool first_ifd = true;
        while (!todo.empty() && seen.size() < MAX_IFDS) {
            const std::uint64_t at = todo.front();
            todo.erase(todo.begin());
            if (at == 0 || !seen.insert(at).second) {
                continue;
            }
            const auto entries = ifd(src, at);
            std::uint64_t jpeg_offset = 0;
            std::uint64_t jpeg_length = 0;
            std::uint64_t strip = 0;
            std::uint64_t strip_length = 0;
            std::uint64_t strips = 0;
            for (const auto& e : entries) {
                switch (e.tag) {
                    case 0x112:
                        if (first_ifd) {
                            orientation = static_cast<int>(std::min<std::uint64_t>(first(src, e), 255));
                        }
                        break;
                    case 0x201:
                        jpeg_offset = first(src, e);
                        break;
                    case 0x202:
                        jpeg_length = first(src, e);
                        break;
                    case 0x111:
                        strip = first(src, e);
                        strips = e.count;
                        break;
                    case 0x117:
                        strip_length = first(src, e);
                        break;
                    case 0x14a:
                        for (const auto v : values(src, e, 16)) {
                            todo.push_back(v);
                        }
                        break;
                    case 0x2e:
                        // Panasonic RW2: JpgFromRaw, stored inline as undefined bytes
                        if (e.kind == 7) {
                            add_jpeg(src, base_ + u32(e.raw.data()), e.count, found);
                        }
                        break;
                    default:
                        break;
                }
            }
            if (jpeg_offset > 0 && jpeg_length > 0) {
                add_jpeg(src, base_ + jpeg_offset, jpeg_length, found);
            }
            if (strips == 1 && strip > 0 && strip_length > 0) {
                add_jpeg(src, base_ + strip, strip_length, found);  // checked to be a viewable JPEG
            }
            first_ifd = false;
            const std::uint64_t next = next_ifd(src, at, entries.size());
            if (next > 0) {
                todo.push_back(next);
            }
        }
        return orientation;
    }

private:
    unsigned u16(const std::uint8_t* b) const { return big_ ? be16(b) : static_cast<unsigned>(b[1] << 8 | b[0]); }
    std::uint32_t u32(const std::uint8_t* b) const {
        return big_ ? be32(b)
                    : static_cast<std::uint32_t>(b[3]) << 24 | static_cast<std::uint32_t>(b[2]) << 16 |
                          static_cast<std::uint32_t>(b[1]) << 8 | b[0];
    }

    std::uint64_t next_ifd(Source& src, std::uint64_t at, std::size_t count) const {
        const std::uint64_t pos = base_ + at + 2 + 12 * static_cast<std::uint64_t>(count);
        if (pos + 4 > src.size()) {
            return 0;
        }
        return u32(src.bytes(pos, 4).data());
    }

    std::vector<Entry> ifd(Source& src, std::uint64_t at) const {
        const std::uint64_t pos = base_ + at;
        if (pos + 2 > src.size()) {
            return {};
        }
        const std::size_t count = u16(src.bytes(pos, 2).data());
        if (count > MAX_ENTRIES || pos + 2 + 12 * count > src.size()) {
            return {};
        }
        const auto b = src.bytes(pos + 2, 12 * count);
        std::vector<Entry> out;
        out.reserve(count);
        for (std::size_t i = 0; i < count; ++i) {
            const std::uint8_t* e = &b[i * 12];
            Entry entry;
            entry.tag = static_cast<std::uint16_t>(u16(e));
            entry.kind = static_cast<std::uint16_t>(u16(e + 2));
            entry.count = u32(e + 4);
            std::memcpy(entry.raw.data(), e + 8, 4);
            out.push_back(entry);
        }
        return out;
    }

    static std::uint64_t type_size(const Entry& e) {
        switch (e.kind) {
            case 3:
            case 8:
                return 2;
            case 4:
            case 9:
            case 13:
                return 4;
            default:
                return 1;
        }
    }

    /// The first value as a number (SHORT or LONG); 0 when it can't be read.
    std::uint64_t first(Source& src, const Entry& e) const {
        const std::uint64_t size = type_size(e);
        const auto value = [&](const std::uint8_t* b) -> std::uint64_t {
            switch (size) {
                case 2:
                    return u16(b);
                case 4:
                    return u32(b);
                default:
                    return b[0];
            }
        };
        if (e.count == 1 || size * e.count <= 4) {
            return value(e.raw.data());
        }
        try {
            return value(src.bytes(base_ + u32(e.raw.data()), size).data());
        } catch (const Error&) {
            return 0;
        }
    }

    /// Up to `max` LONG values (sub-IFD offsets).
    std::vector<std::uint64_t> values(Source& src, const Entry& e, std::uint64_t max) const {
        const std::size_t n = static_cast<std::size_t>(std::min(e.count, max));
        if (type_size(e) != 4 || n == 0) {
            return {};
        }
        std::vector<std::uint8_t> b;
        if (n == 1) {
            b.assign(e.raw.begin(), e.raw.end());
        } else {
            b = src.bytes(base_ + u32(e.raw.data()), 4 * n);
        }
        std::vector<std::uint64_t> out;
        for (std::size_t i = 0; i + 4 <= b.size(); i += 4) {
            out.push_back(u32(&b[i]));
        }
        return out;
    }

    std::uint64_t base_ = 0;
    bool big_ = false;
    std::uint64_t first_ifd_ = 0;
};

// ---- Fujifilm RAF ----

void raf(Source& src, std::vector<Candidate>& found) {
    const auto b = src.bytes(84, 8);
    add_jpeg(src, be32(&b[0]), be32(&b[4]), found);
}

// ---- Canon CR3 ----

struct IsoBox {
    std::array<char, 4> kind{};
    std::uint64_t content = 0;
    std::uint64_t end = 0;
    bool is(const char* k) const { return std::memcmp(kind.data(), k, 4) == 0; }
};

/// The ISO media boxes between `from` and `to` (one level).
void boxes(Source& src, std::uint64_t from, std::uint64_t to, std::vector<IsoBox>& out) {
    std::uint64_t pos = from;
    for (int i = 0; i < 10'000; ++i) {
        if (pos + 8 > to) {
            break;
        }
        const auto h = src.bytes(pos, 8);
        std::uint64_t size = be32(&h[0]);
        IsoBox box;
        std::memcpy(box.kind.data(), &h[4], 4);
        std::uint64_t content = pos + 8;
        if (size == 1) {
            if (pos + 16 > to) {
                break;
            }
            size = be64(src.bytes(pos + 8, 8).data());
            content = pos + 16;
        } else if (size == 0) {
            size = to - pos;
        }
        if (size < content - pos || size > UINT64_MAX - pos || pos + size > to) {
            break;
        }
        box.content = content;
        box.end = pos + size;
        out.push_back(box);
        pos += size;
    }
}

/// Finds the PRVW preview; returns the orientation from the CMT1 (TIFF IFD0) box, or 0.
int cr3(Source& src, std::vector<Candidate>& found) {
    int orientation = 0;
    std::vector<IsoBox> top;
    boxes(src, 0, src.size(), top);
    std::vector<IsoBox> candidates = top;
    for (const auto& m : top) {
        if (m.is("moov")) {
            boxes(src, m.content, m.end, candidates);  // Canon's uuid box is inside
        }
    }
    for (const auto& b : candidates) {
        if (!b.is("uuid") || b.end - b.content < 16) {
            continue;
        }
        const auto uuid = src.bytes(b.content, 16);
        std::vector<IsoBox> inner;
        if (std::equal(uuid.begin(), uuid.end(), CR3_CANON_UUID.begin())) {
            boxes(src, b.content + 16, b.end, inner);
            for (const auto& cmt1 : inner) {
                if (cmt1.is("CMT1")) {
                    if (const auto tiff = Tiff::open(src, cmt1.content)) {
                        orientation = tiff->orientation(src);
                    }
                }
            }
        } else if (std::equal(uuid.begin(), uuid.end(), CR3_PREVIEW_UUID.begin())) {
            // 8 bytes, then a PRVW box: a few size fields, then the JPEG
            boxes(src, b.content + 24, b.end, inner);
            for (const auto& prvw : inner) {
                if (!prvw.is("PRVW")) {
                    continue;
                }
                const auto window = src.bytes(prvw.content, std::min(prvw.end, prvw.content + 64) - prvw.content);
                for (std::size_t i = 0; i + 3 <= window.size(); ++i) {
                    if (window[i] == 0xff && window[i + 1] == 0xd8 && window[i + 2] == 0xff) {
                        const std::uint64_t jpeg = prvw.content + i;
                        add_jpeg(src, jpeg, prvw.end - jpeg, found);
                        break;
                    }
                }
            }
        }
    }
    return orientation;
}

}  // namespace

bool is_raw(std::string_view extension) {
    return image_ext::is_raw(extension);
}

int exif_orientation(std::span<const std::uint8_t> jpeg) {
    MemSource src(jpeg);
    std::size_t pos = 2;
    for (int i = 0; i < 64; ++i) {
        if (pos + 4 > jpeg.size() || jpeg[pos] != 0xff) {
            return 0;
        }
        const std::uint8_t marker = jpeg[pos + 1];
        const std::size_t len = be16(&jpeg[pos + 2]);
        if (marker == 0xe1 && len > 8 && pos + 10 <= jpeg.size() && std::memcmp(&jpeg[pos + 4], "Exif\0\0", 6) == 0) {
            try {
                const auto t = Tiff::open(src, pos + 10);
                return t ? t->orientation(src) : 0;
            } catch (const Error&) {
                return 0;
            }
        }
        if (marker == 0xda || len < 2) {
            return 0;
        }
        pos += 2 + len;
    }
    return 0;
}

std::optional<Preview> read(Source& src, std::uint32_t min_side) {
    try {
        const std::uint64_t size = src.size();
        std::vector<Candidate> found;
        const auto head = src.bytes(0, std::min<std::uint64_t>(size, 16));
        int orientation = 0;
        if (starts_with(head, 0, "FUJIFILMCCD-RAW")) {
            raf(src, found);
        } else if (head.size() >= 12 && starts_with(head, 4, "ftypcrx ")) {
            orientation = cr3(src, found);
        } else {
            const auto tiff = Tiff::open(src, 0);
            if (!tiff) {
                return std::nullopt;
            }
            orientation = tiff->collect(src, found);
        }
        const auto best = choose(found, min_side);
        if (!best) {
            return std::nullopt;
        }
        Preview p;
        p.jpeg = src.bytes(best->offset, best->length);
        if (orientation == 0) {
            orientation = exif_orientation(p.jpeg);  // unknown so far: the JPEG's own EXIF says
        }
        p.width = best->width;
        p.height = best->height;
        p.orientation = orientation == 0 ? 1 : orientation;
        return p;
    } catch (const Error&) {
        return std::nullopt;  // cut off or damaged structures: nothing to show, not an error
    }
}

std::optional<Preview> read(const std::filesystem::path& path, std::uint32_t min_side) {
    FileSource source(path);
    return read(source, min_side);
}

}  // namespace fileem::img::raw
