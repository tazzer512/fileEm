#include "img/jpeg2000.h"

#include <openjpeg.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <memory>

#include "core/image_extensions.h"

namespace fileem::img::jpeg2000 {

namespace {

constexpr unsigned MAX_COMPONENTS = 8;

// OpenJPEG prints to stderr unless told otherwise: collect errors, drop warnings and info.
void on_error(const char* msg, void* data) {
    auto* last = static_cast<std::string*>(data);
    if (last != nullptr && msg != nullptr) {
        *last = msg;
    }
}
void on_quiet(const char*, void*) {}

struct StreamData {
    Source* src;
    std::uint64_t pos;
};

OPJ_SIZE_T stream_read(void* buffer, OPJ_SIZE_T n, void* user) {
    auto* d = static_cast<StreamData*>(user);
    try {
        const std::uint64_t size = d->src->size();
        if (d->pos >= size) {
            return static_cast<OPJ_SIZE_T>(-1);
        }
        const std::size_t len = static_cast<std::size_t>(std::min<std::uint64_t>(n, size - d->pos));
        d->src->read(d->pos, len, static_cast<std::uint8_t*>(buffer));
        d->pos += len;
        return len;
    } catch (...) {
        return static_cast<OPJ_SIZE_T>(-1);
    }
}

OPJ_OFF_T stream_skip(OPJ_OFF_T n, void* user) {
    auto* d = static_cast<StreamData*>(user);
    const std::int64_t target = static_cast<std::int64_t>(d->pos) + n;
    if (target < 0 || static_cast<std::uint64_t>(target) > d->src->size()) {
        return -1;
    }
    d->pos = static_cast<std::uint64_t>(target);
    return n;
}

OPJ_BOOL stream_seek(OPJ_OFF_T offset, void* user) {
    auto* d = static_cast<StreamData*>(user);
    if (offset < 0 || static_cast<std::uint64_t>(offset) > d->src->size()) {
        return OPJ_FALSE;
    }
    d->pos = static_cast<std::uint64_t>(offset);
    return OPJ_TRUE;
}

struct StreamDeleter {
    void operator()(opj_stream_t* s) const { opj_stream_destroy(s); }
};
struct CodecDeleter {
    void operator()(opj_codec_t* c) const { opj_destroy_codec(c); }
};
struct ImageDeleter {
    void operator()(opj_image_t* i) const { opj_image_destroy(i); }
};

/// One OpenJPEG decoder over a Source, with its header read.
struct Decoder {
    StreamData data;
    std::unique_ptr<opj_stream_t, StreamDeleter> stream;
    std::unique_ptr<opj_codec_t, CodecDeleter> codec;
    std::unique_ptr<opj_image_t, ImageDeleter> image;
    std::string last_error;

    /// False when this isn't JPEG 2000 or the header is unusable. `reduce` halvings are skipped.
    bool open(Source& src, unsigned reduce) {
        data = {&src, 0};
        std::array<std::uint8_t, 12> head{};
        if (src.size() < head.size()) {
            return false;
        }
        src.read(0, head.size(), head.data());
        static constexpr std::array<std::uint8_t, 12> jp2_signature = {0,   0,   0,    0x0c, 'j',  'P',
                                                                       ' ', ' ', 0x0d, 0x0a, 0x87, 0x0a};
        OPJ_CODEC_FORMAT format;
        if (head == jp2_signature) {
            format = OPJ_CODEC_JP2;
        } else if (head[0] == 0xff && head[1] == 0x4f && head[2] == 0xff && head[3] == 0x51) {
            format = OPJ_CODEC_J2K;
        } else {
            return false;
        }
        stream.reset(opj_stream_create(1 << 16, OPJ_TRUE));
        if (!stream) {
            return false;
        }
        opj_stream_set_user_data(stream.get(), &data, nullptr);
        opj_stream_set_user_data_length(stream.get(), src.size());
        opj_stream_set_read_function(stream.get(), stream_read);
        opj_stream_set_skip_function(stream.get(), stream_skip);
        opj_stream_set_seek_function(stream.get(), stream_seek);
        codec.reset(opj_create_decompress(format));
        if (!codec) {
            return false;
        }
        opj_set_info_handler(codec.get(), on_quiet, nullptr);
        opj_set_warning_handler(codec.get(), on_quiet, nullptr);
        opj_set_error_handler(codec.get(), on_error, &last_error);
        opj_dparameters_t params;
        opj_set_default_decoder_parameters(&params);
        params.cp_reduce = reduce;
        if (!opj_setup_decoder(codec.get(), &params)) {
            return false;
        }
        opj_image_t* raw = nullptr;
        if (!opj_read_header(stream.get(), codec.get(), &raw) || raw == nullptr) {
            return false;
        }
        image.reset(raw);
        return true;
    }

    int levels() const {
        opj_codestream_info_v2_t* raw = opj_get_cstr_info(codec.get());
        if (raw == nullptr) {
            return 0;
        }
        const int n = raw->m_default_tile_info.tccp_info != nullptr
                          ? static_cast<int>(raw->m_default_tile_info.tccp_info[0].numresolutions) - 1
                          : 0;
        opj_destroy_cstr_info(&raw);
        return std::clamp(n, 0, 32);
    }
};

/// A sample scaled to 0-255 from `prec` bits (signed samples are shifted to unsigned first).
std::uint8_t to8(std::int64_t v, unsigned prec, bool sgnd) {
    if (sgnd && prec > 0 && prec <= 31) {
        v += static_cast<std::int64_t>(1) << (prec - 1);
    }
    if (prec == 8) {
        return static_cast<std::uint8_t>(std::clamp<std::int64_t>(v, 0, 255));
    }
    if (prec == 0 || prec > 31) {
        return 0;
    }
    const std::int64_t max = (static_cast<std::int64_t>(1) << prec) - 1;
    return static_cast<std::uint8_t>(
        std::lround(static_cast<double>(std::clamp<std::int64_t>(v, 0, max)) * 255.0 / static_cast<double>(max)));
}

std::uint8_t clamp8(double v) {
    return static_cast<std::uint8_t>(std::clamp(std::lround(v), 0l, 255l));
}

/// The image's decoded components as RGBA at the grid of the first full-size component.
std::optional<Image> to_image(const opj_image_t& img, int full_w, int full_h, const std::stop_token& stop) {
    const unsigned n = img.numcomps;
    if (n == 0 || n > MAX_COMPONENTS || img.comps == nullptr) {
        return std::nullopt;
    }
    // the output grid: the component that is not subsampled (normally the first)
    const opj_image_comp_t* grid = &img.comps[0];
    for (unsigned c = 0; c < n; ++c) {
        if (img.comps[c].dx == 1 && img.comps[c].dy == 1) {
            grid = &img.comps[c];
            break;
        }
    }
    const int w = static_cast<int>(grid->w);
    const int h = static_cast<int>(grid->h);
    if (rgba_bytes(w, h) == 0) {
        return std::nullopt;
    }
    for (unsigned c = 0; c < n; ++c) {
        if (img.comps[c].data == nullptr || img.comps[c].w == 0 || img.comps[c].h == 0) {
            return std::nullopt;
        }
    }
    // a component marked alpha counts only next to another one (Java: hasAlpha && bands > 1)
    int alpha = -1;
    for (unsigned c = 0; n > 1 && c < n; ++c) {
        if (img.comps[c].alpha != 0) {
            alpha = static_cast<int>(c);
            break;
        }
    }
    std::vector<unsigned> colors;
    for (unsigned c = 0; c < n; ++c) {
        if (static_cast<int>(c) != alpha) {
            colors.push_back(c);
        }
    }
    if (colors.empty()) {
        return std::nullopt;
    }
    const bool cmyk = img.color_space == OPJ_CLRSPC_CMYK && colors.size() == 4;
    const bool sycc = img.color_space == OPJ_CLRSPC_SYCC && colors.size() >= 3;
    const bool grey = colors.size() <= 2;

    const auto sample = [&](unsigned comp, int x, int y) -> std::uint8_t {
        const opj_image_comp_t& c = img.comps[comp];
        std::size_t sx = static_cast<std::size_t>(x);
        std::size_t sy = static_cast<std::size_t>(y);
        if (c.w != grid->w || c.h != grid->h) {
            sx = std::min<std::size_t>(sx * c.w / static_cast<std::size_t>(w), c.w - 1);
            sy = std::min<std::size_t>(sy * c.h / static_cast<std::size_t>(h), c.h - 1);
        }
        return to8(c.data[sy * c.w + sx], c.prec, c.sgnd != 0);
    };

    Image out;
    out.rgba.resize(static_cast<std::size_t>(w) * static_cast<std::size_t>(h) * 4);
    out.width = w;
    out.height = h;
    out.full_width = full_w;
    out.full_height = full_h;
    std::uint8_t* o = out.rgba.data();
    for (int y = 0; y < h; ++y) {
        check(stop);
        for (int x = 0; x < w; ++x, o += 4) {
            const std::uint8_t a = alpha >= 0 ? sample(static_cast<unsigned>(alpha), x, y) : 255;
            if (cmyk) {
                const unsigned k = 255u - sample(colors[3], x, y);
                for (int i = 0; i < 3; ++i) {
                    o[i] = static_cast<std::uint8_t>((255u - sample(colors[static_cast<std::size_t>(i)], x, y)) * k /
                                                     255u);
                }
            } else if (grey) {
                o[0] = o[1] = o[2] = sample(colors[0], x, y);
            } else if (sycc) {
                const double yy = sample(colors[0], x, y);
                const double cb = sample(colors[1], x, y) - 128.0;
                const double cr = sample(colors[2], x, y) - 128.0;
                o[0] = clamp8(yy + 1.402 * cr);
                o[1] = clamp8(yy - 0.344136 * cb - 0.714136 * cr);
                o[2] = clamp8(yy + 1.772 * cb);
            } else {
                // RGB, or an ICC profile's three channels taken as RGB
                o[0] = sample(colors[0], x, y);
                o[1] = sample(colors[1], x, y);
                o[2] = sample(colors[2], x, y);
            }
            o[3] = a;
        }
    }
    return out;
}

/// The number of columns of the JP2 palette box (`pclr` in `jp2h`), 0 without one: OpenJPEG turns the
/// decoded component into that many full-size components, so the budget must know it before decoding.
unsigned palette_columns(Source& src) {
    struct Box {
        std::uint64_t start;  // of the contents
        std::uint64_t end;
        std::array<std::uint8_t, 4> type;
    };
    // the box at `pos` inside [pos, limit); nullopt when there is none or it doesn't fit
    const auto box_at = [&src](std::uint64_t pos, std::uint64_t limit) -> std::optional<Box> {
        if (limit < pos || limit - pos < 8) {
            return std::nullopt;
        }
        std::array<std::uint8_t, 8> head{};
        src.read(pos, head.size(), head.data());
        std::uint64_t len = be32(head.data());
        std::uint64_t header = 8;
        if (len == 1) {
            if (limit - pos < 16) {
                return std::nullopt;
            }
            std::array<std::uint8_t, 8> wide{};
            src.read(pos + 8, wide.size(), wide.data());
            len = be64(wide.data());
            header = 16;
        } else if (len == 0) {
            len = limit - pos;  // to the end
        }
        if (len < header || len > limit - pos) {
            return std::nullopt;
        }
        return Box{pos + header, pos + len, {head[4], head[5], head[6], head[7]}};
    };
    const auto is = [](const Box& b, const char* t) { return std::memcmp(b.type.data(), t, 4) == 0; };
    unsigned columns = 0;
    constexpr int MAX_BOXES = 4096;
    std::uint64_t pos = 0;
    for (int i = 0; i < MAX_BOXES; ++i) {
        const auto box = box_at(pos, src.size());
        if (!box || is(*box, "jp2c")) {
            break;
        }
        if (is(*box, "jp2h")) {
            std::uint64_t at = box->start;
            for (int k = 0; k < MAX_BOXES; ++k) {
                const auto sub = box_at(at, box->end);
                if (!sub) {
                    break;
                }
                if (is(*sub, "pclr") && sub->end - sub->start >= 3) {
                    std::array<std::uint8_t, 1> npc{};
                    src.read(sub->start + 2, npc.size(), npc.data());
                    columns = std::max<unsigned>(columns, npc[0]);
                }
                at = sub->end;
            }
        }
        pos = box->end;
    }
    return columns;
}

}  // namespace

bool is_jpeg2000(std::string_view extension) {
    return image_ext::is_jpeg2000(extension);
}

int decomposition_levels(Source& source) {
    try {
        Decoder d;
        return d.open(source, 0) ? d.levels() : 0;
    } catch (...) {
        return 0;
    }
}

int decomposition_levels(const std::filesystem::path& path) {
    try {
        FileSource source(path);
        return decomposition_levels(source);
    } catch (...) {
        return 0;
    }
}

std::optional<Image> read(Source& source, int max_side, const std::stop_token& stop, Stats* stats) {
    check(stop);
    const int limit = std::max(1, max_side);
    int levels = 0;
    int full_w = 0;
    int full_h = 0;
    {
        Decoder probe;
        if (!probe.open(source, 0)) {
            return std::nullopt;
        }
        const opj_image_t& im = *probe.image;
        if (im.x1 <= im.x0 || im.y1 <= im.y0) {
            return std::nullopt;
        }
        full_w = static_cast<int>(std::min<OPJ_UINT32>(im.x1 - im.x0, INT32_MAX));
        full_h = static_cast<int>(std::min<OPJ_UINT32>(im.y1 - im.y0, INT32_MAX));
        levels = probe.levels();
    }
    if (stats != nullptr) {
        stats->jp2_levels = levels;
    }
    // halvings: as many as keep the longer side at least the limit
    const std::int64_t longer = std::max(full_w, full_h);
    unsigned skip = 0;
    while (static_cast<int>(skip) < levels &&
           (longer + (std::int64_t{2} << skip) - 1) / (std::int64_t{2} << skip) >= limit) {
        ++skip;
    }
    Decoder d;
    if (!d.open(source, skip)) {
        return std::nullopt;
    }
    opj_image_t& im = *d.image;
    if (im.numcomps == 0 || im.numcomps > MAX_COMPONENTS || im.comps == nullptr) {
        return std::nullopt;
    }
    // the decoded size, from the header: nothing is allocated before it is known to be affordable
    const std::uint64_t rw = ((static_cast<std::uint64_t>(im.x1) + (1ull << skip) - 1) >> skip) -
                             ((static_cast<std::uint64_t>(im.x0) + (1ull << skip) - 1) >> skip);
    const std::uint64_t rh = ((static_cast<std::uint64_t>(im.y1) + (1ull << skip) - 1) >> skip) -
                             ((static_cast<std::uint64_t>(im.y0) + (1ull << skip) - 1) >> skip);
    if (rw == 0 || rh == 0 || rw * rh > MAX_DECODE_PIXELS) {
        return std::nullopt;
    }
    // OpenJPEG keeps every component as 32-bit samples, and a palette expands the decoded ones into its
    // columns while they are still held: refuse what that would cost beyond the budget
    const unsigned columns = palette_columns(source);
    if (columns > MAX_COMPONENTS ||
        rw * rh * (static_cast<std::uint64_t>(im.numcomps) + columns) * 4 > MAX_DECODE_BYTES) {
        return std::nullopt;
    }
    check(stop);
    if (!opj_decode(d.codec.get(), d.stream.get(), d.image.get()) ||
        !opj_end_decompress(d.codec.get(), d.stream.get())) {
        return std::nullopt;
    }
    check(stop);
    auto image = to_image(*d.image, full_w, full_h, stop);
    if (!image) {
        return std::nullopt;
    }
    if (stats != nullptr) {
        stats->jp2_decoded_width = image->width;
        stats->jp2_decoded_height = image->height;
    }
    return fit(std::move(*image), limit, stop);
}

std::optional<Image> read(const std::filesystem::path& path, int max_side, const std::stop_token& stop, Stats* stats) {
    FileSource source(path);
    return read(source, max_side, stop, stats);
}

}  // namespace fileem::img::jpeg2000
