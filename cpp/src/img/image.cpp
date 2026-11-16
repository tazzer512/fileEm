#include "img/image.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace fileem::img {

std::array<std::uint8_t, 4> Image::pixel(int x, int y) const {
    const std::size_t i =
        (static_cast<std::size_t>(y) * static_cast<std::size_t>(width) + static_cast<std::size_t>(x)) * 4;
    return {rgba.at(i), rgba.at(i + 1), rgba.at(i + 2), rgba.at(i + 3)};
}

std::uint64_t rgba_bytes(std::int64_t w, std::int64_t h) {
    if (w <= 0 || h <= 0 || w > INT32_MAX || h > INT32_MAX) {
        return 0;
    }
    // w, h < 2^31: the product fits in 64 bits
    const std::uint64_t bytes = static_cast<std::uint64_t>(w) * static_cast<std::uint64_t>(h) * 4;
    return bytes > MAX_DECODE_BYTES ? 0 : bytes;
}

std::vector<std::uint8_t> shrink(const std::uint8_t* src, int w, int h, int nw, int nh, const std::stop_token& stop) {
    const auto W = static_cast<std::size_t>(w);
    const auto H = static_cast<std::size_t>(h);
    const auto NW = static_cast<std::size_t>(nw);
    const auto NH = static_cast<std::size_t>(nh);
    std::vector<std::uint8_t> out(NW * NH * 4);
    for (std::size_t y = 0; y < NH; ++y) {
        check(stop);
        const std::size_t y0 = y * H / NH;
        const std::size_t y1 = std::max((y + 1) * H / NH, y0 + 1);
        for (std::size_t x = 0; x < NW; ++x) {
            const std::size_t x0 = x * W / NW;
            const std::size_t x1 = std::max((x + 1) * W / NW, x0 + 1);
            std::uint64_t sum[4] = {0, 0, 0, 0};
            for (std::size_t yy = y0; yy < y1; ++yy) {
                const std::uint8_t* px = src + (yy * W + x0) * 4;
                for (std::size_t xx = x0; xx < x1; ++xx, px += 4) {
                    for (int c = 0; c < 4; ++c) {
                        sum[c] += px[c];
                    }
                }
            }
            const std::uint64_t count = static_cast<std::uint64_t>(y1 - y0) * (x1 - x0);
            std::uint8_t* o = &out[(y * NW + x) * 4];
            for (int c = 0; c < 4; ++c) {
                o[c] = static_cast<std::uint8_t>(sum[c] / count);
            }
        }
    }
    return out;
}

Image fit(Image image, int max_side, const std::stop_token& stop) {
    const int w = image.width;
    const int h = image.height;
    max_side = std::max(max_side, 1);
    if (std::max(w, h) <= max_side) {
        return image;
    }
    const double scale = static_cast<double>(max_side) / static_cast<double>(std::max(w, h));
    const int nw = std::max(1, static_cast<int>(std::lround(w * scale)));
    const int nh = std::max(1, static_cast<int>(std::lround(h * scale)));
    Image out;
    out.rgba = shrink(image.rgba.data(), w, h, nw, nh, stop);
    out.width = nw;
    out.height = nh;
    out.full_width = image.full_width;
    out.full_height = image.full_height;
    return out;
}

Image oriented(Image image, int orientation, const std::stop_token& stop) {
    if (orientation < 2 || orientation > 8 || image.rgba.empty()) {
        return image;
    }
    const int w = image.width;
    const int h = image.height;
    const bool swap = orientation >= 5;
    const int ow = swap ? h : w;
    Image out;
    out.rgba.resize(image.rgba.size());
    out.width = swap ? h : w;
    out.height = swap ? w : h;
    out.full_width = swap ? image.full_height : image.full_width;
    out.full_height = swap ? image.full_width : image.full_height;
    for (int y = 0; y < h; ++y) {
        check(stop);
        for (int x = 0; x < w; ++x) {
            int nx = 0;
            int ny = 0;
            switch (orientation) {
                case 2:
                    nx = w - 1 - x;
                    ny = y;
                    break;  // mirrored
                case 3:
                    nx = w - 1 - x;
                    ny = h - 1 - y;
                    break;  // upside down
                case 4:
                    nx = x;
                    ny = h - 1 - y;
                    break;  // mirrored vertically
                case 5:
                    nx = y;
                    ny = x;
                    break;  // transposed
                case 6:
                    nx = h - 1 - y;
                    ny = x;
                    break;  // turn 90 degrees clockwise
                case 7:
                    nx = h - 1 - y;
                    ny = w - 1 - x;
                    break;  // transversed
                default:
                    nx = y;
                    ny = w - 1 - x;
                    break;  // 8: turn 90 degrees counter-clockwise
            }
            const auto from =
                (static_cast<std::size_t>(y) * static_cast<std::size_t>(w) + static_cast<std::size_t>(x)) * 4;
            const auto to =
                (static_cast<std::size_t>(ny) * static_cast<std::size_t>(ow) + static_cast<std::size_t>(nx)) * 4;
            std::copy_n(&image.rgba[from], 4, &out.rgba[to]);
        }
    }
    return out;
}

}  // namespace fileem::img
