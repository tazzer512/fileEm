#include "img/decode.h"

#include <algorithm>
#include <array>
#include <mutex>

#include "core/file_types.h"
#include "core/fs_util.h"
#include "core/image_extensions.h"
#include "img/jpeg2000.h"
#include "img/netpbm.h"
#include "img/psd.h"
#include "img/raw.h"
#include "img/tga.h"

namespace fileem::img {

namespace {

std::mutex g_decoder_mutex;
std::shared_ptr<CommonDecoder> g_decoder;

std::string lower(std::string_view s) {
    std::string out(s);
    for (auto& c : out) {
        if (c >= 'A' && c <= 'Z') {
            c = static_cast<char>(c - 'A' + 'a');
        }
    }
    return out;
}

/// An embedded JPEG (raw files, Photoshop thumbnails): shrunk, then turned by `orientation`.
std::optional<Image> decode_jpeg(const std::vector<std::uint8_t>& jpeg, int max_side, int orientation,
                                 const std::stop_token& stop) {
    const auto decoder = common_decoder();
    if (!decoder) {
        return std::nullopt;
    }
    MemSource src(jpeg);
    auto decoded = decoder->decode(src, max_side);
    if (!decoded) {
        return std::nullopt;
    }
    check(stop);
    Image fitted = fit(std::move(decoded->image), max_side, stop);
    return oriented(std::move(fitted), orientation, stop);
}

std::optional<Image> decode_any(Source& source, std::string_view ext, int max_side, const std::stop_token& stop,
                                Stats* stats) {
    max_side = std::max(max_side, 1);
    check(stop);
    switch (format_of(ext).value_or(Format::Common)) {
        case Format::Common: {
            const auto decoder = common_decoder();
            if (!decoder) {
                return std::nullopt;
            }
            auto decoded = decoder->decode(source, max_side);
            if (!decoded) {
                return std::nullopt;
            }
            check(stop);
            return oriented(fit(std::move(decoded->image), max_side, stop), decoded->orientation, stop);
        }
        case Format::Psd: {
            auto p = psd::read(source, max_side, stop, stats);
            if (!p) {
                return std::nullopt;
            }
            if (p->pixels) {
                return std::move(p->pixels);
            }
            return decode_jpeg(p->jpeg, max_side, 1, stop);
        }
        case Format::Raw: {
            auto p = raw::read(source, static_cast<std::uint32_t>(max_side));
            if (!p) {
                return std::nullopt;
            }
            check(stop);
            return decode_jpeg(p->jpeg, max_side, p->orientation, stop);
        }
        case Format::Jpeg2000:
            return jpeg2000::read(source, max_side, stop, stats);
        case Format::Netpbm:
            return netpbm::read(source, max_side, stop);
        case Format::Tga:
            return tga::read(source, max_side, stop);
    }
    return std::nullopt;
}

}  // namespace

std::optional<Format> format_of(std::string_view extension) {
    const std::string ext = lower(extension);
    if (image_ext::is_common(ext)) {
        return Format::Common;
    }
    if (psd::is_psd(ext))
        return Format::Psd;
    if (raw::is_raw(ext))
        return Format::Raw;
    if (jpeg2000::is_jpeg2000(ext))
        return Format::Jpeg2000;
    if (netpbm::is_netpbm(ext))
        return Format::Netpbm;
    if (tga::is_tga(ext))
        return Format::Tga;
    return std::nullopt;
}

std::uint64_t max_file_size(Format f) {
    return f == Format::Common ? (40ull << 20) : (8ull << 30);
}

void set_common_decoder(std::shared_ptr<CommonDecoder> decoder) {
    std::lock_guard lock(g_decoder_mutex);
    g_decoder = std::move(decoder);
}

std::shared_ptr<CommonDecoder> common_decoder() {
    std::lock_guard lock(g_decoder_mutex);
    return g_decoder;
}

std::optional<Image> decode(Source& source, std::string_view extension, int max_side, const std::stop_token& stop,
                            Stats* stats) {
    try {
        return decode_any(source, lower(extension), max_side, stop, stats);
    } catch (...) {
        // Interrupted, a damaged file, bad_alloc, a decoder's own exception: one picture lost
        return std::nullopt;
    }
}

std::optional<Image> decode(const std::filesystem::path& path, int max_side, const std::stop_token& stop,
                            Stats* stats) {
    try {
        const std::string name = fs_util::to_utf8(path.filename());
        const std::string ext = file_types::extension(name, false);
        if (!fs_util::is_regular_file(path)) {
            return std::nullopt;  // a pipe named like a picture would keep this thread waiting forever
        }
        FileSource source(path);
        return decode(source, ext, max_side, stop, stats);
    } catch (...) {
        return std::nullopt;
    }
}

}  // namespace fileem::img
