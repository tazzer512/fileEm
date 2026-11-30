#include "img/rotate.h"

#include <array>
#include <cstring>

namespace fileem::img::rotation {

namespace {

/// An orientation as "mirror left-right (or not), then turn clockwise this many quarters": EXIF's eight values.
struct Turn {
    bool mirror;
    int quarters;
};

constexpr std::array<Turn, 9> TURNS = {{
    {false, 0},  // 0: unknown, as 1
    {false, 0},  // 1: upright
    {true, 0},   // 2: mirrored
    {false, 2},  // 3: upside down
    {true, 2},   // 4: mirrored top to bottom
    {true, 3},   // 5: transposed
    {false, 1},  // 6: turned clockwise
    {true, 1},   // 7: transversed
    {false, 3},  // 8: turned counter-clockwise
}};

constexpr std::size_t IFD_ENTRY = 12;
constexpr std::uint16_t ORIENTATION_TAG = 0x0112;
constexpr std::uint16_t SHORT = 3;
constexpr std::size_t MAX_SEGMENT = 0xffff;  // a segment's length field, its own two bytes included

class Tiff {
public:
    Tiff(std::uint8_t* data, std::size_t size, bool big) : data_(data), size_(size), big_(big) {}

    bool fits(std::size_t at, std::size_t n) const { return at <= size_ && n <= size_ - at; }
    std::uint16_t u16(std::size_t at) const {
        return big_ ? static_cast<std::uint16_t>(data_[at] << 8 | data_[at + 1])
                    : static_cast<std::uint16_t>(data_[at + 1] << 8 | data_[at]);
    }
    std::uint32_t u32(std::size_t at) const {
        return big_ ? static_cast<std::uint32_t>(u16(at)) << 16 | u16(at + 2)
                    : static_cast<std::uint32_t>(u16(at + 2)) << 16 | u16(at);
    }
    static void put16(std::uint8_t* to, std::uint16_t v, bool big) {
        to[big ? 0 : 1] = static_cast<std::uint8_t>(v >> 8);
        to[big ? 1 : 0] = static_cast<std::uint8_t>(v);
    }
    static void put32(std::uint8_t* to, std::uint32_t v, bool big) {
        put16(to + (big ? 0 : 2), static_cast<std::uint16_t>(v >> 16), big);
        put16(to + (big ? 2 : 0), static_cast<std::uint16_t>(v), big);
    }

private:
    std::uint8_t* data_;
    std::size_t size_;
    bool big_;
};

std::size_t be16(const std::uint8_t* p) {
    return static_cast<std::size_t>(p[0]) << 8 | p[1];
}

/// The orientation entry's 12 bytes: SHORT, one value, the value inline.
void orientation_entry(std::uint8_t* to, int orientation, bool big) {
    Tiff::put16(to, ORIENTATION_TAG, big);
    Tiff::put16(to + 2, SHORT, big);
    Tiff::put32(to + 4, 1, big);
    std::memset(to + 8, 0, 4);
    Tiff::put16(to + 8, static_cast<std::uint16_t>(orientation), big);
}

/// The JPEG with the Exif segment at `seg` (marker at seg, length `len`) given `orientation`.
std::optional<std::vector<std::uint8_t>> with_exif(std::span<const std::uint8_t> jpeg, std::size_t seg, std::size_t len,
                                                   int orientation) {
    const std::size_t tiff_at = seg + 10;  // FF E1, the length, "Exif\0\0"
    std::vector<std::uint8_t> tiff(jpeg.begin() + static_cast<std::ptrdiff_t>(tiff_at),
                                   jpeg.begin() + static_cast<std::ptrdiff_t>(seg + 2 + len));
    if (tiff.size() < 8) {
        return std::nullopt;
    }
    bool big;
    if (tiff[0] == 'M' && tiff[1] == 'M') {
        big = true;
    } else if (tiff[0] == 'I' && tiff[1] == 'I') {
        big = false;
    } else {
        return std::nullopt;
    }
    Tiff t(tiff.data(), tiff.size(), big);
    if (t.u16(2) != 42) {
        return std::nullopt;
    }
    const std::size_t ifd = t.u32(4);
    if (!t.fits(ifd, 2)) {
        return std::nullopt;
    }
    const std::size_t n = t.u16(ifd);
    if (!t.fits(ifd + 2, n * IFD_ENTRY + 4)) {
        return std::nullopt;
    }
    std::size_t insert_at = n;  // the entry index the tag goes before (entries are sorted by tag)
    for (std::size_t i = 0; i < n; ++i) {
        const std::size_t e = ifd + 2 + i * IFD_ENTRY;
        const std::uint16_t tag = t.u16(e);
        if (tag == ORIENTATION_TAG) {
            orientation_entry(&tiff[e], orientation, big);
            std::vector<std::uint8_t> out(jpeg.begin(), jpeg.end());
            std::memcpy(&out[tiff_at], tiff.data(), tiff.size());
            return out;
        }
        if (tag > ORIENTATION_TAG && insert_at == n) {
            insert_at = i;
        }
    }
    // no tag: IFD0 again, with it, after everything else in the block; only the header's pointer to IFD0 changes
    const std::size_t at = tiff.size() + (tiff.size() % 2);  // IFDs start on a word boundary
    const std::size_t new_size = at + 2 + (n + 1) * IFD_ENTRY + 4;
    if (8 + new_size > MAX_SEGMENT) {
        return std::nullopt;
    }
    std::vector<std::uint8_t> grown(new_size, 0);
    std::memcpy(grown.data(), tiff.data(), tiff.size());
    Tiff::put16(&grown[at], static_cast<std::uint16_t>(n + 1), big);
    std::uint8_t* entries = &grown[at + 2];
    const std::uint8_t* old_entries = &tiff[ifd + 2];
    std::memcpy(entries, old_entries, insert_at * IFD_ENTRY);
    orientation_entry(entries + insert_at * IFD_ENTRY, orientation, big);
    std::memcpy(entries + (insert_at + 1) * IFD_ENTRY, old_entries + insert_at * IFD_ENTRY, (n - insert_at) * IFD_ENTRY);
    std::memcpy(entries + (n + 1) * IFD_ENTRY, old_entries + n * IFD_ENTRY, 4);  // the next IFD (IFD1, thumbnail)
    Tiff::put32(&grown[4], static_cast<std::uint32_t>(at), big);

    std::vector<std::uint8_t> out;
    out.reserve(jpeg.size() + new_size - tiff.size());
    out.insert(out.end(), jpeg.begin(), jpeg.begin() + static_cast<std::ptrdiff_t>(tiff_at));
    out.insert(out.end(), grown.begin(), grown.end());
    out.insert(out.end(), jpeg.begin() + static_cast<std::ptrdiff_t>(seg + 2 + len), jpeg.end());
    const std::size_t seg_len = 8 + new_size;
    out[seg + 2] = static_cast<std::uint8_t>(seg_len >> 8);
    out[seg + 3] = static_cast<std::uint8_t>(seg_len);
    return out;
}

/// A new Exif segment holding only the orientation, inserted at `at`.
std::vector<std::uint8_t> with_new_exif(std::span<const std::uint8_t> jpeg, std::size_t at, int orientation) {
    std::array<std::uint8_t, 36> seg{0xff, 0xe1, 0, 34, 'E', 'x', 'i', 'f', 0, 0, 'M', 'M', 0, 42, 0, 0, 0, 8, 0, 1};
    orientation_entry(&seg[20], orientation, true);  // then four zero bytes: no next IFD
    std::vector<std::uint8_t> out;
    out.reserve(jpeg.size() + seg.size());
    out.insert(out.end(), jpeg.begin(), jpeg.begin() + static_cast<std::ptrdiff_t>(at));
    out.insert(out.end(), seg.begin(), seg.end());
    out.insert(out.end(), jpeg.begin() + static_cast<std::ptrdiff_t>(at), jpeg.end());
    return out;
}

}  // namespace

int compose(int orientation, int quarter_turns_cw) {
    const Turn from = TURNS[orientation >= 1 && orientation <= 8 ? orientation : 1];
    const int quarters = ((from.quarters + quarter_turns_cw) % 4 + 4) % 4;
    for (int o = 1; o <= 8; ++o) {
        if (TURNS[o].mirror == from.mirror && TURNS[o].quarters == quarters) {
            return o;
        }
    }
    return 1;  // unreachable: every (mirror, quarters) pair is one of the eight
}

std::optional<std::vector<std::uint8_t>> jpeg_with_orientation(std::span<const std::uint8_t> jpeg, int orientation) {
    if (orientation < 1 || orientation > 8 || jpeg.size() < 4 || jpeg[0] != 0xff || jpeg[1] != 0xd8) {
        return std::nullopt;
    }
    std::size_t pos = 2;
    std::size_t insert_at = 2;  // a new Exif segment goes after SOI, or after a JFIF APP0 there
    for (int i = 0; i < 256; ++i) {
        if (pos + 4 > jpeg.size() || jpeg[pos] != 0xff) {
            return std::nullopt;
        }
        const std::uint8_t marker = jpeg[pos + 1];
        if (marker == 0xda || (marker >= 0xc0 && marker <= 0xcf && marker != 0xc4 && marker != 0xc8 && marker != 0xcc)) {
            return with_new_exif(jpeg, insert_at, orientation);  // a frame or the scan: no Exif before it
        }
        const std::size_t len = be16(&jpeg[pos + 2]);
        if (len < 2 || pos + 2 + len > jpeg.size()) {
            return std::nullopt;
        }
        if (marker == 0xe1 && len >= 16 && std::memcmp(&jpeg[pos + 4], "Exif\0\0", 6) == 0) {
            return with_exif(jpeg, pos, len, orientation);
        }
        if (marker == 0xe0 && pos == insert_at) {
            insert_at = pos + 2 + len;
        }
        pos += 2 + len;
    }
    return std::nullopt;
}

}  // namespace fileem::img::rotation
