#include "img/netpbm.h"

#include <algorithm>
#include <cmath>

#include "core/image_extensions.h"

namespace fileem::img::netpbm {

namespace {

/// Larger sides are refused: a damaged header shouldn't make us allocate gigabytes.
constexpr std::uint32_t MAX_SIDE = 1u << 18;

/// Sequential reading over a Source with a small buffer; the end of the data is an img::Error.
class Input {
public:
    explicit Input(Source& src) : src_(src) {}

    /// The next byte, -1 at the end.
    int byte() {
        if (pos_ < buf_start_ || pos_ >= buf_start_ + buf_.size()) {
            if (pos_ >= src_.size()) {
                return -1;
            }
            const std::size_t n = static_cast<std::size_t>(std::min<std::uint64_t>(1u << 16, src_.size() - pos_));
            buf_.resize(n);
            src_.read(pos_, n, buf_.data());
            buf_start_ = pos_;
        }
        return buf_[static_cast<std::size_t>(pos_++ - buf_start_)];
    }

    void read_exact(std::uint8_t* out, std::size_t n) {
        src_.read(pos_, n, out);  // throws past the end
        pos_ += n;
    }

    /// Moves past `n` bytes without reading them; throws when they aren't all there.
    void skip(std::uint64_t n) {
        if (!src_.contains(pos_, n)) {
            throw Error("end of file");
        }
        pos_ += n;
    }

    int skip_space() {
        int c = byte();
        for (;;) {
            if (c == '#') {
                while (c != '\n' && c != '\r' && c != -1) {
                    c = byte();
                }
            } else if (c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == 0x0c || c == 0x0b) {
                c = byte();
            } else if (c == -1) {
                throw Error("end of file");
            } else {
                return c;
            }
        }
    }

    /// The next decimal number, skipping whitespace and # comments; eats the one character after it.
    std::uint32_t number() {
        int c = skip_space();
        if (c < '0' || c > '9') {
            throw Error("number expected");
        }
        std::uint64_t n = 0;
        while (c >= '0' && c <= '9') {
            n = n * 10 + static_cast<std::uint64_t>(c - '0');
            if (n > INT32_MAX) {
                throw Error("number too big");
            }
            c = byte();
        }
        return static_cast<std::uint32_t>(n);
    }

    /// A P1 pixel: a single 0 or 1 (they need no spaces between them).
    std::uint32_t bit() {
        const int c = skip_space();
        if (c != '0' && c != '1') {
            throw Error("0 or 1 expected");
        }
        return static_cast<std::uint32_t>(c - '0');
    }

private:
    Source& src_;
    std::uint64_t pos_ = 0;
    std::uint64_t buf_start_ = 0;
    std::vector<std::uint8_t> buf_;
};

std::optional<Image> decode(Input& in, int max_side, const std::stop_token& stop) {
    if (in.byte() != 'P') {
        return std::nullopt;
    }
    const int k = in.byte();
    if (k < '1' || k > '6') {
        return std::nullopt;
    }
    const int kind = k - '0';
    const std::uint32_t w = in.number();
    const std::uint32_t h = in.number();
    const bool bitmap = kind == 1 || kind == 4;
    const std::uint32_t maxval = bitmap ? 1 : in.number();
    if (w == 0 || h == 0 || w > MAX_SIDE || h > MAX_SIDE || maxval == 0 || maxval > 65535) {
        return std::nullopt;
    }
    // after the header comes exactly one whitespace character before binary data (number() ate it)
    const bool text = kind <= 3;
    const std::size_t channels = (kind == 3 || kind == 6) ? 3 : 1;
    const std::size_t bytes_per_sample = maxval > 255 ? 2 : 1;

    const std::uint32_t limit = static_cast<std::uint32_t>(std::max(max_side, 1));
    const std::uint32_t step =
        std::max<std::uint32_t>(std::max(w, h) / limit, 1);  // the result stays at least the limit, then shrinks
    const std::uint32_t ow = (w + step - 1) / step;
    const std::uint32_t oh = (h + step - 1) / step;
    if (rgba_bytes(ow, oh) == 0) {
        return std::nullopt;
    }
    std::vector<std::uint8_t> out(static_cast<std::size_t>(ow) * oh * 4);
    const std::size_t row_bytes = bitmap ? (w + 7) / 8 : static_cast<std::size_t>(w) * channels * bytes_per_sample;
    std::vector<std::uint8_t> row(text ? 0 : row_bytes);
    std::uint32_t samples[3] = {0, 0, 0};
    const auto scale = [&](std::uint32_t v) -> std::uint8_t {
        if (maxval == 255) {
            return static_cast<std::uint8_t>(std::min<std::uint32_t>(v, 255));
        }
        return static_cast<std::uint8_t>(
            std::lround(static_cast<double>(std::min(v, maxval)) * 255.0 / static_cast<double>(maxval)));
    };
    for (std::uint32_t y = 0; y < h; ++y) {
        check(stop);
        const bool keep = y % step == 0;
        if (!text) {
            if (!keep) {
                in.skip(row.size());
                continue;
            }
            in.read_exact(row.data(), row.size());
        }
        for (std::uint32_t x = 0; x < w; ++x) {
            if (text) {
                for (std::size_t c = 0; c < channels; ++c) {
                    samples[c] = kind == 1 ? in.bit() : in.number();
                }
            } else if (bitmap) {
                samples[0] = (row[x >> 3] >> (7 - (x & 7))) & 1u;
            } else {
                for (std::size_t c = 0; c < channels; ++c) {
                    const std::size_t at = (static_cast<std::size_t>(x) * channels + c) * bytes_per_sample;
                    samples[c] =
                        bytes_per_sample == 2 ? static_cast<std::uint32_t>(row[at]) << 8 | row[at + 1] : row[at];
                }
            }
            if (!keep || x % step != 0) {
                continue;
            }
            std::uint8_t rgba[4];
            if (bitmap) {
                const std::uint8_t v = samples[0] == 1 ? 0 : 255;  // 1 is black
                rgba[0] = rgba[1] = rgba[2] = v;
            } else if (channels == 1) {
                rgba[0] = rgba[1] = rgba[2] = scale(samples[0]);
            } else {
                rgba[0] = scale(samples[0]);
                rgba[1] = scale(samples[1]);
                rgba[2] = scale(samples[2]);
            }
            rgba[3] = 255;
            std::copy_n(rgba, 4, &out[(static_cast<std::size_t>(y / step) * ow + x / step) * 4]);
        }
    }
    Image image;
    image.rgba = std::move(out);
    image.width = static_cast<int>(ow);
    image.height = static_cast<int>(oh);
    image.full_width = static_cast<int>(w);
    image.full_height = static_cast<int>(h);
    return fit(std::move(image), static_cast<int>(limit), stop);
}

}  // namespace

bool is_netpbm(std::string_view e) {
    return image_ext::is_netpbm(e);
}

std::optional<Image> read(Source& source, int max_side, const std::stop_token& stop) {
    Input in(source);
    try {
        return decode(in, max_side, stop);
    } catch (const Error&) {
        return std::nullopt;  // damaged or cut off
    }
}

std::optional<Image> read(const std::filesystem::path& path, int max_side, const std::stop_token& stop) {
    FileSource source(path);
    return read(source, max_side, stop);
}

}  // namespace fileem::img::netpbm
