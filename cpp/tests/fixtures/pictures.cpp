// Small pictures in formats Qt reads but can't write (fixtures.h).
#include <algorithm>

#include "fixtures.h"

namespace fileem::fixtures {

namespace {

void le16(Bytes& out, int v) {
    out.push_back(static_cast<std::uint8_t>(v & 0xff));
    out.push_back(static_cast<std::uint8_t>(v >> 8 & 0xff));
}

void le32(Bytes& out, std::size_t v) {
    le16(out, static_cast<int>(v & 0xffff));
    le16(out, static_cast<int>(v >> 16 & 0xffff));
}

void colour_bytes(Bytes& out, std::uint32_t c) {
    out.push_back(static_cast<std::uint8_t>(c >> 16));
    out.push_back(static_cast<std::uint8_t>(c >> 8));
    out.push_back(static_cast<std::uint8_t>(c));
}

}  // namespace

Bytes gif(int w, int h, const std::vector<std::uint32_t>& colours, int hundredths, int again) {
    Bytes out{'G', 'I', 'F', '8', '9', 'a'};
    le16(out, w);
    le16(out, h);
    out.insert(out.end(), {0xf6, 0, 0});  // 128 colours for all frames
    for (std::size_t i = 0; i < 128; ++i) {
        colour_bytes(out, i < colours.size() ? colours[i] : 0);
    }
    if (again >= 0) {
        out.insert(out.end(), {0x21, 0xff, 11, 'N', 'E', 'T', 'S', 'C', 'A', 'P', 'E', '2', '.', '0', 3, 1});
        le16(out, again);
        out.push_back(0);
    }
    for (std::size_t f = 0; f < colours.size(); ++f) {
        out.insert(out.end(), {0x21, 0xf9, 4, 0});
        le16(out, hundredths);
        out.insert(out.end(), {0, 0, 0x2c, 0, 0, 0, 0});
        le16(out, w);
        le16(out, h);
        out.push_back(0);
        // LZW with codes of 8 bits all the way: the table is cleared (128) before it would grow to 9
        out.push_back(7);
        Bytes codes;
        for (int left = w * h; left > 0; left -= 100) {
            codes.push_back(128);
            codes.insert(codes.end(), static_cast<std::size_t>(std::min(left, 100)), static_cast<std::uint8_t>(f));
        }
        codes.push_back(129);
        for (std::size_t at = 0; at < codes.size(); at += 255) {
            const std::size_t n = std::min<std::size_t>(255, codes.size() - at);
            out.push_back(static_cast<std::uint8_t>(n));
            out.insert(out.end(), codes.begin() + static_cast<std::ptrdiff_t>(at),
                       codes.begin() + static_cast<std::ptrdiff_t>(at + n));
        }
        out.push_back(0);
    }
    out.push_back(0x3b);
    return out;
}

Bytes tga(int w, int h, std::uint32_t colour, bool packed) {
    Bytes out{0, 0, static_cast<std::uint8_t>(packed ? 10 : 2), 0, 0, 0, 0, 0, 0, 0, 0, 0};
    le16(out, w);
    le16(out, h);
    out.insert(out.end(), {24, 0});
    const int black = w * (h / 2);  // the bottom rows come first
    for (int i = 0; i < w * h;) {
        const std::uint32_t c = i < black ? 0 : colour;
        const int run = packed ? std::min(128, (i < black ? black : w * h) - i) : 1;
        if (packed) {
            out.push_back(static_cast<std::uint8_t>(0x80 | (run - 1)));
        }
        out.insert(out.end(), {static_cast<std::uint8_t>(c), static_cast<std::uint8_t>(c >> 8),
                               static_cast<std::uint8_t>(c >> 16)});
        i += run;
    }
    return out;
}

Bytes ico(const std::vector<std::pair<int, Bytes>>& pngs) {
    Bytes out;
    le16(out, 0);
    le16(out, 1);
    le16(out, static_cast<int>(pngs.size()));
    std::size_t at = 6 + 16 * pngs.size();
    for (const auto& [side, png] : pngs) {
        out.insert(out.end(), {static_cast<std::uint8_t>(side), static_cast<std::uint8_t>(side), 0, 0});
        le16(out, 1);
        le16(out, 32);
        le32(out, png.size());
        le32(out, at);
        at += png.size();
    }
    for (const auto& [side, png] : pngs) {
        out.insert(out.end(), png.begin(), png.end());
    }
    return out;
}

}  // namespace fileem::fixtures
