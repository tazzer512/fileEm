#include "img/psd.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "core/image_extensions.h"

namespace fileem::img::psd {

namespace {

constexpr int RESOURCE_THUMBNAIL = 1036;
constexpr std::uint32_t MAX_SIDE_PSD = 30'000;
constexpr std::uint32_t MAX_SIDE_PSB = 300'000;

[[noreturn]] void bad(const char* what) {
    throw Error(what);
}

/// PackBits: n >= 0 copies n + 1 bytes, n < 0 repeats the next byte 1 - n times (-128 is a no-op).
void unpack_bits(const std::vector<std::uint8_t>& input, std::vector<std::uint8_t>& out) {
    std::size_t i = 0;
    std::size_t o = 0;
    while (o < out.size() && i < input.size()) {
        const auto n = static_cast<std::int8_t>(input[i]);
        ++i;
        if (n >= 0) {
            const std::size_t len = static_cast<std::size_t>(n) + 1;
            const std::size_t count = std::min(len, out.size() - o);
            if (input.size() - i < count) {
                bad("Truncated RLE row");
            }
            std::memcpy(&out[o], &input[i], count);
            o += count;
            i += len;
        } else if (n != -128) {
            if (i >= input.size()) {
                bad("Truncated RLE row");
            }
            const std::uint8_t v = input[i++];
            const std::size_t count = std::min(static_cast<std::size_t>(1 - n), out.size() - o);
            std::fill_n(out.begin() + static_cast<std::ptrdiff_t>(o), count, v);
            o += count;
        }
    }
}

bool uniform(const std::vector<std::uint8_t>& rgba) {
    for (std::size_t i = 4; i + 4 <= rgba.size(); i += 4) {
        if (std::memcmp(&rgba[i], rgba.data(), 4) != 0) {
            return false;
        }
    }
    return true;
}

class Parser {
public:
    Parser(Source& src, const std::stop_token& stop, Stats* stats) : src_(src), stop_(stop), stats_(stats) {}

    std::optional<Preview> read(int max_side) {
        if (bytes(4) != std::vector<std::uint8_t>{'8', 'B', 'P', 'S'}) {
            bad("Not a Photoshop file");
        }
        const unsigned version = u16();
        if (version != 1 && version != 2) {
            bad("Unknown Photoshop version");
        }
        psb_ = version == 2;
        pos_ += 6;  // reserved
        channels_ = u16();
        height_ = u32();
        width_ = u32();
        depth_ = u16();
        mode_ = u16();
        const std::uint32_t max_dim = psb_ ? MAX_SIDE_PSB : MAX_SIDE_PSD;
        if (channels_ < 1 || channels_ > 56 || width_ < 1 || width_ > max_dim || height_ < 1 || height_ > max_dim) {
            bad("Unsupported Photoshop dimensions");
        }
        const std::uint64_t color_data = u32();
        if (mode_ == 2 && color_data >= 768) {
            palette_ = bytes(768);
            pos_ += color_data - 768;
        } else {
            pos_ += color_data;
        }
        const std::uint64_t resources_len = u32();  // a statement of its own: u32() moves pos_
        const std::uint64_t resources_end = resources_len + pos_;
        read_resources(resources_end);
        pos_ = resources_end;
        const std::uint64_t layers = psb_ ? u64() : u32();
        pos_ += layers;

        // a broken composite falls back to the embedded thumbnail
        std::optional<Image> composite;
        try {
            composite = read_composite(max_side);
        } catch (const Interrupted&) {
            throw;
        } catch (const std::exception&) {
            composite.reset();
        }
        Preview out;
        if (composite && (jpeg_.empty() || !uniform(composite->rgba))) {
            out.pixels = std::move(composite);
            return out;
        }
        if (!jpeg_.empty()) {
            out.jpeg = std::move(jpeg_);
            return out;
        }
        return std::nullopt;
    }

private:
    /// Finds the JPEG thumbnail (resource 1036) among the image resources.
    void read_resources(std::uint64_t end) {
        while (pos_ + 12 <= end) {
            if (bytes(4) != std::vector<std::uint8_t>{'8', 'B', 'I', 'M'}) {
                return;
            }
            const unsigned id = u16();
            const std::uint64_t name_len = bytes(1)[0];
            pos_ += name_len + ((name_len + 1) % 2 == 0 ? 0 : 1);  // Pascal string padded to even
            const std::uint64_t size = u32();
            const std::uint64_t next = pos_ + size + size % 2;
            if (id == RESOURCE_THUMBNAIL && size > 28) {
                const std::uint32_t format = u32();
                pos_ += 24;  // width, height, row bytes, total size, compressed size, bpp + planes
                if (format == 1 && size - 28 < (16u << 20)) {
                    jpeg_ = bytes(size - 28);
                }
            }
            pos_ = next;
        }
    }

    std::optional<Image> read_composite(int max_side) {
        const unsigned compression = u16();
        if (compression > 1 || (depth_ != 1 && depth_ != 8 && depth_ != 16)) {
            return std::nullopt;  // ZIP is rare for the composite: use the thumbnail
        }
        const std::size_t ch = channels_;
        // the channels each output component reads
        std::vector<std::size_t> used;
        switch (mode_) {
            case 3:
                if (ch >= 4)
                    used = {0, 1, 2, 3};
                else if (ch >= 3)
                    used = {0, 1, 2};
                break;
            case 1:
            case 8:
                used = ch >= 2 ? std::vector<std::size_t>{0, 1} : std::vector<std::size_t>{0};
                break;
            case 2:
                if (!palette_.empty())
                    used = {0};
                break;
            case 4:
                if (ch >= 4)
                    used = {0, 1, 2, 3};
                break;
            case 0:
                if (depth_ == 1)
                    used = {0};
                break;
            default:
                break;  // Lab, multichannel
        }
        if (used.empty()) {
            return std::nullopt;
        }
        const std::size_t w = width_;
        const std::size_t h = height_;
        const double scale =
            std::min(static_cast<double>(max_side) / static_cast<double>(std::max(width_, height_)), 1.0);
        const std::size_t ow =
            std::max<std::size_t>(1, static_cast<std::size_t>(std::llround(static_cast<double>(w) * scale)));
        const std::size_t oh =
            std::max<std::size_t>(1, static_cast<std::size_t>(std::llround(static_cast<double>(h) * scale)));
        if (rgba_bytes(static_cast<std::int64_t>(ow), static_cast<std::int64_t>(oh)) == 0) {
            return std::nullopt;
        }
        const std::size_t row_bytes = (w * depth_ + 7) / 8;
        const auto source_row = [&](std::size_t y) {
            return std::min(static_cast<std::size_t>((static_cast<double>(y) + 0.5) * static_cast<double>(h) /
                                                     static_cast<double>(oh)),
                            h - 1);
        };
        // RLE: where each sampled (channel, row) starts, and its length; the other rows are only summed
        std::vector<std::size_t> wanted;  // (channel, row) indexes, ascending
        std::vector<std::pair<std::uint64_t, std::size_t>> rle;
        const std::uint64_t data_start = pos_;
        if (compression == 1) {
            const std::size_t rows = ch * h;
            const std::size_t entry = psb_ ? 4 : 2;
            if (!src_.contains(pos_, static_cast<std::uint64_t>(rows) * entry)) {
                bad("Corrupt RLE table");
            }
            for (const std::size_t c : used) {
                for (std::size_t y = 0; y < oh; ++y) {
                    wanted.push_back(c * h + source_row(y));
                }
            }
            std::sort(wanted.begin(), wanted.end());
            wanted.erase(std::unique(wanted.begin(), wanted.end()), wanted.end());
            rle.reserve(wanted.size());
            // PackBits never needs more than a header byte per 128 bytes: anything longer is damage
            const std::size_t max_len = row_bytes + row_bytes / 128 + 2;
            std::uint64_t offset = pos_ + rows * entry;
            std::size_t next = 0;                 // in wanted
            constexpr std::size_t CHUNK = 16384;  // table entries read at a time
            std::vector<std::uint8_t> table;
            for (std::size_t first = 0; first < rows && next < wanted.size(); first += CHUNK) {
                check(stop_);
                const std::size_t n = std::min(CHUNK, rows - first);
                table.resize(n * entry);
                src_.read(pos_ + first * entry, table.size(), table.data());
                for (std::size_t i = 0; i < n; ++i) {
                    const std::uint8_t* e = &table[i * entry];
                    const std::size_t len = psb_ ? be32(e) : be16(e);
                    if (next < wanted.size() && wanted[next] == first + i) {
                        if (len > max_len) {
                            bad("Corrupt RLE row length");
                        }
                        rle.emplace_back(offset, len);
                        ++next;
                    }
                    offset += len;
                }
            }
        }
        std::vector<std::size_t> src_cols(ow);
        for (std::size_t x = 0; x < ow; ++x) {
            src_cols[x] = std::min(static_cast<std::size_t>((static_cast<double>(x) + 0.5) * static_cast<double>(w) /
                                                            static_cast<double>(ow)),
                                   w - 1);
        }
        Image out;
        out.rgba.reserve(ow * oh * 4);
        std::vector<std::vector<std::uint8_t>> comp(used.size(), std::vector<std::uint8_t>(ow));
        std::vector<std::uint8_t> row(row_bytes);
        for (std::size_t y = 0; y < oh; ++y) {
            check(stop_);
            const std::size_t sy = source_row(y);
            for (std::size_t c = 0; c < used.size(); ++c) {
                const std::size_t index = used[c] * h + sy;
                if (compression == 1) {
                    const auto found = std::lower_bound(wanted.begin(), wanted.end(), index);
                    const auto [at, len] = rle[static_cast<std::size_t>(found - wanted.begin())];
                    unpack_bits(bytes_at(at, len), row);
                    if (stats_ != nullptr) {
                        ++stats_->psd_rows_decompressed;
                    }
                } else {
                    src_.read(checked_add(data_start, index * row_bytes), row_bytes, row.data());
                }
                for (std::size_t x = 0; x < ow; ++x) {
                    comp[c][x] = sample(row, src_cols[x]);
                }
            }
            for (std::size_t x = 0; x < ow; ++x) {
                push_rgba(out.rgba, comp, x);
            }
        }
        out.width = static_cast<int>(ow);
        out.height = static_cast<int>(oh);
        out.full_width = static_cast<int>(width_);
        out.full_height = static_cast<int>(height_);
        return out;
    }

    /// The 8-bit value of column `x` in a decoded row.
    std::uint8_t sample(const std::vector<std::uint8_t>& row, std::size_t x) const {
        switch (depth_) {
            case 1:
                return ((row[x >> 3] >> (7 - (x & 7))) & 1) == 1 ? 0 : 255;  // bitmap: 1 is black
            case 16:
                return row[x * 2];  // big-endian: the high byte
            default:
                return row[x];
        }
    }

    void push_rgba(std::vector<std::uint8_t>& out, const std::vector<std::vector<std::uint8_t>>& comp,
                   std::size_t x) const {
        const auto v = [&](std::size_t c) { return comp[c][x]; };
        switch (mode_) {
            case 3:
                out.insert(out.end(), {v(0), v(1), v(2), static_cast<std::uint8_t>(comp.size() > 3 ? v(3) : 255)});
                break;
            case 4: {
                // Photoshop stores CMYK inverted: 255 means no ink
                const unsigned k = v(3);
                const auto ink = [&](std::size_t c) {
                    return static_cast<std::uint8_t>(static_cast<unsigned>(v(c)) * k / 255);
                };
                out.insert(out.end(), {ink(0), ink(1), ink(2), std::uint8_t{255}});
                break;
            }
            case 2: {
                const std::size_t i = v(0);
                out.insert(out.end(), {palette_[i], palette_[256 + i], palette_[512 + i], std::uint8_t{255}});
                break;
            }
            default:  // grey, duotone, bitmap
                out.insert(out.end(), {v(0), v(0), v(0), static_cast<std::uint8_t>(comp.size() > 1 ? v(1) : 255)});
                break;
        }
    }

    // ---- reading ----

    static std::uint64_t checked_add(std::uint64_t a, std::uint64_t b) {
        if (b > UINT64_MAX - a) {
            bad("Corrupt length");
        }
        return a + b;
    }

    std::vector<std::uint8_t> bytes_at(std::uint64_t pos, std::uint64_t len) {
        if (len > INT32_MAX) {
            bad("Corrupt length");
        }
        return src_.bytes(pos, len);  // the size is checked before the buffer exists
    }

    std::vector<std::uint8_t> bytes(std::uint64_t n) {
        auto b = bytes_at(pos_, n);
        pos_ += n;
        return b;
    }

    unsigned u16() {
        const auto b = bytes(2);
        return be16(b.data());
    }

    std::uint32_t u32() {
        const auto b = bytes(4);
        return be32(b.data());
    }

    std::uint64_t u64() {
        const auto b = bytes(8);
        const std::uint64_t v = be64(b.data());
        if (v > static_cast<std::uint64_t>(INT64_MAX)) {
            bad("Corrupt length");
        }
        return v;
    }

    Source& src_;
    const std::stop_token& stop_;
    Stats* stats_;
    std::uint64_t pos_ = 0;
    bool psb_ = false;
    std::size_t channels_ = 0;
    std::uint32_t width_ = 0;
    std::uint32_t height_ = 0;
    unsigned depth_ = 0;
    unsigned mode_ = 0;
    std::vector<std::uint8_t> palette_;
    std::vector<std::uint8_t> jpeg_;
};

}  // namespace

bool is_psd(std::string_view extension) {
    return image_ext::is_psd(extension);
}

std::optional<Preview> read(Source& source, int max_side, const std::stop_token& stop, Stats* stats) {
    return Parser(source, stop, stats).read(std::max(1, max_side));
}

std::optional<Preview> read(const std::filesystem::path& path, int max_side, const std::stop_token& stop,
                            Stats* stats) {
    FileSource source(path);
    return read(source, max_side, stop, stats);
}

}  // namespace fileem::img::psd
