#include "core/text.h"

namespace fileem::text {

char32_t next(std::string_view s, std::size_t& pos) {
    const auto b0 = static_cast<unsigned char>(s[pos]);
    if (b0 < 0x80) {
        ++pos;
        return b0;
    }
    int len = 0;
    char32_t cp = 0;
    char32_t min = 0;
    if (b0 >= 0xC2 && b0 <= 0xDF) {
        len = 2;
        cp = b0 & 0x1Fu;
        min = 0x80;
    } else if (b0 >= 0xE0 && b0 <= 0xEF) {
        len = 3;
        cp = b0 & 0x0Fu;
        min = 0x800;
    } else if (b0 >= 0xF0 && b0 <= 0xF4) {
        len = 4;
        cp = b0 & 0x07u;
        min = 0x10000;
    }
    if (len == 0 || pos + static_cast<std::size_t>(len) > s.size()) {
        ++pos;
        return kRawByteBase + b0;
    }
    for (int i = 1; i < len; ++i) {
        const auto b = static_cast<unsigned char>(s[pos + static_cast<std::size_t>(i)]);
        if ((b & 0xC0) != 0x80) {
            ++pos;
            return kRawByteBase + b0;
        }
        cp = (cp << 6) | (b & 0x3Fu);
    }
    if (cp < min || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) {
        ++pos;
        return kRawByteBase + b0;
    }
    pos += static_cast<std::size_t>(len);
    return cp;
}

std::vector<char32_t> decode(std::string_view s) {
    std::vector<char32_t> out;
    out.reserve(s.size());
    for (std::size_t pos = 0; pos < s.size();) {
        out.push_back(next(s, pos));
    }
    return out;
}

void append(std::string& out, char32_t cp) {
    if (cp >= kRawByteBase) {
        out.push_back(static_cast<char>(cp - kRawByteBase));
    } else if (cp < 0x80) {
        out.push_back(static_cast<char>(cp));
    } else if (cp < 0x800) {
        out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp < 0x10000) {
        out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else {
        out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
}

std::string encode(const std::vector<char32_t>& cps) {
    std::string out;
    out.reserve(cps.size());
    for (const char32_t cp : cps) {
        append(out, cp);
    }
    return out;
}

namespace {

constexpr bool in(char32_t c, char32_t lo, char32_t hi) {
    return c >= lo && c <= hi;
}

}  // namespace

char32_t to_lower(char32_t c) {
    if (c < 0x80) {
        return in(c, 'A', 'Z') ? c + 32 : c;
    }
    if (in(c, 0xC0, 0xDE)) {
        return c == 0xD7 ? c : c + 32;
    }
    if (c == 0x130) {
        return 'i';
    }
    if (in(c, 0x100, 0x137) || in(c, 0x14A, 0x177)) {
        return (c % 2 == 0) ? c + 1 : c;
    }
    if (in(c, 0x139, 0x148) || in(c, 0x179, 0x17E)) {
        return (c % 2 == 1) ? c + 1 : c;
    }
    if (c == 0x178) {
        return 0xFF;
    }
    if (c == 0x386) {
        return 0x3AC;
    }
    if (in(c, 0x388, 0x38A)) {
        return c + 37;
    }
    if (c == 0x38C) {
        return 0x3CC;
    }
    if (c == 0x38E || c == 0x38F) {
        return c + 63;
    }
    if (in(c, 0x391, 0x3AB) && c != 0x3A2) {
        return c + 32;
    }
    if (in(c, 0x400, 0x40F)) {
        return c + 80;
    }
    if (in(c, 0x410, 0x42F)) {
        return c + 32;
    }
    if (in(c, 0x460, 0x481) || in(c, 0x48A, 0x4BF)) {
        return (c % 2 == 0) ? c + 1 : c;
    }
    if (in(c, 0x531, 0x556)) {
        return c + 48;
    }
    if (in(c, 0x1E00, 0x1E95) || in(c, 0x1EA0, 0x1EFF)) {
        return (c % 2 == 0) ? c + 1 : c;
    }
    if (in(c, 0xFF21, 0xFF3A)) {
        return c + 32;
    }
    return c;
}

char32_t to_upper(char32_t c) {
    if (c < 0x80) {
        return in(c, 'a', 'z') ? c - 32 : c;
    }
    if (c == 0xB5) {
        return 0x39C;
    }
    if (in(c, 0xE0, 0xFE)) {
        return c == 0xF7 ? c : c - 32;
    }
    if (c == 0xFF) {
        return 0x178;
    }
    if (c == 0x131) {
        return 'I';
    }
    if (c == 0x17F) {
        return 'S';
    }
    if (in(c, 0x101, 0x137) || in(c, 0x14B, 0x177)) {
        return (c % 2 == 1) ? c - 1 : c;
    }
    if (in(c, 0x13A, 0x148) || in(c, 0x17A, 0x17E)) {
        return (c % 2 == 0) ? c - 1 : c;
    }
    if (c == 0x3AC) {
        return 0x386;
    }
    if (in(c, 0x3AD, 0x3AF)) {
        return c - 37;
    }
    if (c == 0x3C2) {
        return 0x3A3;
    }
    if (in(c, 0x3B1, 0x3CB)) {
        return c - 32;
    }
    if (c == 0x3CC) {
        return 0x38C;
    }
    if (c == 0x3CD || c == 0x3CE) {
        return c - 63;
    }
    if (in(c, 0x430, 0x44F)) {
        return c - 32;
    }
    if (in(c, 0x450, 0x45F)) {
        return c - 80;
    }
    if (in(c, 0x461, 0x481) || in(c, 0x48B, 0x4BF)) {
        return (c % 2 == 1) ? c - 1 : c;
    }
    if (in(c, 0x561, 0x586)) {
        return c - 48;
    }
    if (in(c, 0x1E01, 0x1E95) || in(c, 0x1EA1, 0x1EFF)) {
        return (c % 2 == 1) ? c - 1 : c;
    }
    if (in(c, 0xFF41, 0xFF5A)) {
        return c - 32;
    }
    return c;
}

char32_t fold(char32_t c) {
    return c < 0x80 ? (in(c, 'A', 'Z') ? c + 32 : c) : to_lower(to_upper(c));
}

std::string to_lower(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (std::size_t pos = 0; pos < s.size();) {
        append(out, to_lower(next(s, pos)));
    }
    return out;
}

std::string to_upper(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (std::size_t pos = 0; pos < s.size();) {
        append(out, to_upper(next(s, pos)));
    }
    return out;
}

bool is_space(char32_t c) {
    return c == ' ' || in(c, 0x09, 0x0D) || in(c, 0x1C, 0x1F) || c == 0x1680 || in(c, 0x2000, 0x2006) ||
           in(c, 0x2008, 0x200A) || c == 0x2028 || c == 0x2029 || c == 0x205F || c == 0x3000;
}

bool is_blank(std::string_view s) {
    for (std::size_t pos = 0; pos < s.size();) {
        if (!is_space(next(s, pos))) {
            return false;
        }
    }
    return true;
}

std::string strip(std::string_view s) {
    const auto cps = decode(s);
    std::size_t lo = 0;
    std::size_t hi = cps.size();
    while (lo < hi && is_space(cps[lo])) {
        ++lo;
    }
    while (hi > lo && is_space(cps[hi - 1])) {
        --hi;
    }
    return encode(std::vector<char32_t>(cps.begin() + static_cast<std::ptrdiff_t>(lo),
                                        cps.begin() + static_cast<std::ptrdiff_t>(hi)));
}

std::string trim(std::string_view s) {
    std::size_t lo = 0;
    std::size_t hi = s.size();
    while (lo < hi && static_cast<unsigned char>(s[lo]) <= ' ') {
        ++lo;
    }
    while (hi > lo && static_cast<unsigned char>(s[hi - 1]) <= ' ') {
        --hi;
    }
    return std::string(s.substr(lo, hi - lo));
}

}  // namespace fileem::text
