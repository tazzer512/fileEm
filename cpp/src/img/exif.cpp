#include "img/exif.h"

#include <charconv>
#include <cmath>
#include <cstring>
#include <map>
#include <optional>

namespace fileem::img::exif {

namespace {

constexpr std::size_t ENTRY = 12;
constexpr std::size_t MAX_ENTRIES = 512;
constexpr std::size_t MAX_TEXT = 128;

struct Entry {
    std::uint16_t type = 0;
    std::uint32_t count = 0;
    std::size_t value_at = 0;  ///< where the value is: inline in the entry, or at its offset
};

class Tiff {
public:
    explicit Tiff(std::span<const std::uint8_t> b) : b_(b) {}

    bool open() {
        if (b_.size() < 8) {
            return false;
        }
        if (b_[0] == 'M' && b_[1] == 'M') {
            big_ = true;
        } else if (b_[0] != 'I' || b_[1] != 'I') {
            return false;
        }
        return u16(2) == 42;
    }
    bool fits(std::size_t at, std::size_t n) const { return at <= b_.size() && n <= b_.size() - at; }
    std::uint16_t u16(std::size_t at) const {
        return big_ ? static_cast<std::uint16_t>(b_[at] << 8 | b_[at + 1])
                    : static_cast<std::uint16_t>(b_[at + 1] << 8 | b_[at]);
    }
    std::uint32_t u32(std::size_t at) const {
        return big_ ? static_cast<std::uint32_t>(u16(at)) << 16 | u16(at + 2)
                    : static_cast<std::uint32_t>(u16(at + 2)) << 16 | u16(at);
    }

    /// The entries of the IFD at `at` by tag (none when it doesn't fit).
    std::map<std::uint16_t, Entry> ifd(std::size_t at) const {
        std::map<std::uint16_t, Entry> out;
        if (!fits(at, 2)) {
            return out;
        }
        const std::size_t n = u16(at);
        if (n > MAX_ENTRIES || !fits(at + 2, n * ENTRY)) {
            return out;
        }
        for (std::size_t i = 0; i < n; ++i) {
            const std::size_t e = at + 2 + i * ENTRY;
            Entry entry{u16(e + 2), u32(e + 4), e + 8};
            const std::size_t unit = entry.type == 3 ? 2 : entry.type == 4 ? 4 : entry.type == 5 ? 8 : 1;
            if (static_cast<std::uint64_t>(unit) * entry.count > 4) {
                entry.value_at = u32(e + 8);
            }
            out.emplace(u16(e), entry);
        }
        return out;
    }

    std::optional<std::string> text(const Entry& e) const {
        if (e.type != 2 || e.count == 0 || !fits(e.value_at, e.count)) {
            return std::nullopt;
        }
        std::string s;
        for (std::size_t i = 0; i < e.count && s.size() < MAX_TEXT; ++i) {
            const auto c = static_cast<unsigned char>(b_[e.value_at + i]);
            if (c == 0) {
                break;
            }
            s += c >= 0x20 && c < 0x7f ? static_cast<char>(c) : '?';  // ASCII by the standard; anything else shown as ?
        }
        while (!s.empty() && s.back() == ' ') {
            s.pop_back();
        }
        if (s.empty()) {
            return std::nullopt;
        }
        return s;
    }
    std::optional<double> rational(const Entry& e) const {
        if (e.type != 5 || e.count < 1 || !fits(e.value_at, 8)) {
            return std::nullopt;
        }
        const std::uint32_t num = u32(e.value_at);
        const std::uint32_t den = u32(e.value_at + 4);
        if (den == 0) {
            return std::nullopt;
        }
        return static_cast<double>(num) / den;
    }
    std::optional<std::uint32_t> number(const Entry& e) const {
        if (e.count < 1) {
            return std::nullopt;
        }
        if (e.type == 3 && fits(e.value_at, 2)) {
            return u16(e.value_at);
        }
        if (e.type == 4 && fits(e.value_at, 4)) {
            return u32(e.value_at);
        }
        return std::nullopt;
    }

private:
    std::span<const std::uint8_t> b_;
    bool big_ = false;
};

/// The TIFF block of the Exif segment, or empty.
std::span<const std::uint8_t> exif_block(std::span<const std::uint8_t> jpeg) {
    if (jpeg.size() < 4 || jpeg[0] != 0xff || jpeg[1] != 0xd8) {
        return {};
    }
    std::size_t pos = 2;
    for (int i = 0; i < 64; ++i) {
        if (pos + 4 > jpeg.size() || jpeg[pos] != 0xff) {
            return {};
        }
        const std::uint8_t marker = jpeg[pos + 1];
        const std::size_t len = static_cast<std::size_t>(jpeg[pos + 2]) << 8 | jpeg[pos + 3];
        if (marker == 0xda || len < 2) {
            return {};
        }
        if (marker == 0xe1 && len >= 16 && pos + 10 <= jpeg.size() && std::memcmp(&jpeg[pos + 4], "Exif\0\0", 6) == 0) {
            const std::size_t end = std::min(jpeg.size(), pos + 2 + len);
            return jpeg.subspan(pos + 10, end - (pos + 10));
        }
        pos += 2 + len;
    }
    return {};
}

/// `v` with `decimals` digits after a point (never a locale's comma).
std::string fixed(double v, int decimals) {
    char buf[64];
    const auto r = std::to_chars(buf, buf + sizeof buf, v, std::chars_format::fixed, decimals);
    return std::string(buf, r.ptr);
}

/// "2024:05:01 12:30:00" as "2024-05-01 12:30:00".
std::string date(std::string s) {
    if (s.size() >= 10 && s[4] == ':' && s[7] == ':') {
        s[4] = '-';
        s[7] = '-';
    }
    return s;
}

}  // namespace

std::vector<Field> fields(std::span<const std::uint8_t> jpeg) {
    std::vector<Field> out;
    Tiff t(exif_block(jpeg));
    if (!t.open()) {
        return out;
    }
    const auto ifd0 = t.ifd(t.u32(4));
    std::map<std::uint16_t, Entry> sub;
    if (const auto p = ifd0.find(0x8769); p != ifd0.end()) {
        if (const auto at = t.number(p->second)) {
            sub = t.ifd(*at);
        }
    }
    const auto text = [&](const std::map<std::uint16_t, Entry>& ifd, std::uint16_t tag) -> std::optional<std::string> {
        const auto e = ifd.find(tag);
        return e == ifd.end() ? std::nullopt : t.text(e->second);
    };
    const auto ratio = [&](std::uint16_t tag) -> std::optional<double> {
        const auto e = sub.find(tag);
        return e == sub.end() ? std::nullopt : t.rational(e->second);
    };

    const auto make = text(ifd0, 0x010f);
    const auto model = text(ifd0, 0x0110);
    if (model) {
        // most models already start with the maker ("Canon EOS R6"); others don't ("NIKON CORPORATION" + "NIKON Z 6")
        const bool has_make = make && model->rfind(make->substr(0, make->find(' ')), 0) == 0;
        out.push_back({"Camera", make && !has_make ? *make + " " + *model : *model});
    } else if (make) {
        out.push_back({"Camera", *make});
    }
    if (const auto lens = text(sub, 0xa434)) {
        out.push_back({"Lens", *lens});
    }
    if (const auto taken = text(sub, 0x9003)) {
        out.push_back({"Date taken", date(*taken)});
    } else if (const auto changed = text(ifd0, 0x0132)) {
        out.push_back({"Date", date(*changed)});
    }
    if (const auto s = ratio(0x829a); s && *s > 0) {
        out.push_back({"Exposure", *s >= 0.5 ? fixed(*s, 1) + " s" : "1/" + fixed(1 / *s, 0) + " s"});
    }
    if (const auto f = ratio(0x829d); f && *f > 0) {
        out.push_back({"Aperture", "f/" + fixed(*f, 1)});
    }
    if (const auto e = sub.find(0x8827); e != sub.end()) {
        if (const auto iso = t.number(e->second)) {
            out.push_back({"ISO", std::to_string(*iso)});
        }
    }
    if (const auto mm = ratio(0x920a); mm && *mm > 0) {
        out.push_back({"Focal length", std::abs(*mm - std::round(*mm)) < 0.05 ? fixed(*mm, 0) + " mm"
                                                                              : fixed(*mm, 1) + " mm"});
    }
    if (const auto sw = text(ifd0, 0x0131)) {
        out.push_back({"Software", *sw});
    }
    return out;
}

}  // namespace fileem::img::exif
