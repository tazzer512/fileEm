#include "img/tga.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <utility>
#include <vector>

#include "core/image_extensions.h"

namespace fileem::img::tga {

namespace {

constexpr std::uint64_t kMaxFile = 256ull << 20;

using Pixel = std::array<std::uint8_t, 4>;

std::uint8_t five(unsigned v) {
    return static_cast<std::uint8_t>((v & 31) * 255 / 31);
}

/// A stored colour (blue first) of 16, 24 or 32 bits. `alpha`: whether the fourth byte says how see-through it is.
Pixel colour(const std::uint8_t* p, int bits, bool alpha) {
    if (bits <= 16) {
        const unsigned v = p[0] | static_cast<unsigned>(p[1]) << 8;
        return {five(v >> 10), five(v >> 5), five(v), 255};
    }
    return {p[2], p[1], p[0], bits == 32 && alpha ? p[3] : std::uint8_t{255}};
}

}  // namespace

bool is_tga(std::string_view extension) {
    return image_ext::is_tga(extension);
}

std::optional<Image> read(Source& source, int max_side, const std::stop_token& stop) {
    if (source.size() < 18 || source.size() > kMaxFile) {
        throw Error("not a Targa picture");
    }
    std::vector<std::uint8_t> file(static_cast<std::size_t>(source.size()));
    source.read(0, file.size(), file.data());
    const auto u16 = [&](std::size_t at) { return static_cast<unsigned>(file[at] | file[at + 1] << 8); };
    const bool has_palette = file[1] == 1;
    const int type = file[2];
    const bool packed = type >= 9;
    const int kind = packed ? type - 8 : type;  // 1: palette, 2: true colour, 3: grey
    const std::size_t first = u16(3);
    const std::size_t colours = u16(5);
    const int palette_bits = file[7];
    const int width = static_cast<int>(u16(12));
    const int height = static_cast<int>(u16(14));
    const int bits = file[16];
    const bool right_to_left = (file[17] & 0x10) != 0;
    const bool top_down = (file[17] & 0x20) != 0;
    const auto colour_bits = [](int b) { return b == 15 || b == 16 || b == 24 || b == 32; };
    if (file[1] > 1 || kind < 1 || kind > 3 || width == 0 || height == 0 || rgba_bytes(width, height) == 0 ||
        (has_palette && !colour_bits(palette_bits)) || (kind == 1 && (!has_palette || (bits != 8 && bits != 16))) ||
        (kind == 2 && !colour_bits(bits)) || (kind == 3 && bits != 8 && bits != 16)) {
        throw Error("not a Targa picture");
    }
    const std::size_t palette_at = 18u + file[0];
    const std::size_t palette_step = has_palette ? static_cast<std::size_t>(palette_bits + 7) / 8 : 0;
    std::size_t at = palette_at + colours * palette_step;
    const std::size_t step = static_cast<std::size_t>(bits + 7) / 8;
    const std::size_t pixels = static_cast<std::size_t>(width) * static_cast<std::size_t>(height);
    // a packet holds at most 128 pixels: a file far too short for its size is refused before anything is allocated
    if (at > file.size() || (file.size() - at) / (packed ? step + 1 : step) < (packed ? (pixels + 127) / 128 : pixels)) {
        throw Error("the Targa picture is cut short");
    }
    // many programs leave the fourth byte zero everywhere: then it says nothing
    const auto shown = [&](const std::uint8_t* p, bool alpha) -> Pixel {
        if (kind == 2) {
            return colour(p, bits, alpha);
        }
        if (kind == 3) {
            return {p[0], p[0], p[0], bits == 16 && alpha ? p[1] : std::uint8_t{255}};
        }
        const std::size_t index = bits == 8 ? p[0] : static_cast<std::size_t>(p[0] | p[1] << 8);
        if (index < first || index - first >= colours) {
            return {0, 0, 0, 255};
        }
        return colour(&file[palette_at + (index - first) * palette_step], palette_bits, alpha);
    };
    std::vector<std::uint8_t> rgba(pixels * 4);
    bool see_through = false;
    std::size_t done = 0;
    const auto put = [&](const std::uint8_t* p) {
        const std::size_t row = done / static_cast<std::size_t>(width);
        const std::size_t column = done % static_cast<std::size_t>(width);
        const std::size_t y = top_down ? row : static_cast<std::size_t>(height) - 1 - row;
        const std::size_t x = right_to_left ? static_cast<std::size_t>(width) - 1 - column : column;
        const Pixel c = shown(p, true);
        see_through = see_through || c[3] != 0;
        std::copy(c.begin(), c.end(), rgba.begin() + static_cast<std::ptrdiff_t>((y * static_cast<std::size_t>(width) + x) * 4));
        if (++done % (1u << 16) == 0) {
            check(stop);
        }
    };
    while (done < pixels) {
        std::size_t run = 1;
        bool same = false;
        if (packed) {
            if (at >= file.size()) {
                throw Error("the Targa picture is cut short");
            }
            same = (file[at] & 0x80) != 0;
            run = std::min<std::size_t>((file[at] & 0x7fu) + 1, pixels - done);
            ++at;
        }
        if (file.size() - at < step * (same ? 1 : run)) {
            throw Error("the Targa picture is cut short");
        }
        for (std::size_t i = 0; i < run; ++i) {
            put(&file[at]);
            at += same ? 0 : step;
        }
        at += same ? step : 0;
    }
    if (!see_through) {
        for (std::size_t i = 3; i < rgba.size(); i += 4) {
            rgba[i] = 255;
        }
    }
    return fit(Image(std::move(rgba), width, height), max_side, stop);
}

}  // namespace fileem::img::tga
