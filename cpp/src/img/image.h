#pragma once
// Decoded pictures and the helpers every reader shares: the pixel container, the limits that keep a
// lying header from deciding an allocation, area-averaging shrink and EXIF orientation. No Qt.
#include <array>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <stop_token>
#include <utility>
#include <vector>

namespace fileem::img {

/// The most a decoded picture may take (the same limit as the Rust app's `image` crate default).
/// A header can promise any size; allocating what it says could end the app.
inline constexpr std::uint64_t MAX_DECODE_BYTES = 512ull << 20;
/// JPEG 2000 decodes at about 27 bytes per pixel, so this is some 650 MB.
inline constexpr std::uint64_t MAX_DECODE_PIXELS = 24ull << 20;

/// A file that is damaged or not what its name says; readers throw it, `decode` turns it into "nothing".
struct Error : std::runtime_error {
    using std::runtime_error::runtime_error;
};

/// Thrown by readers when the stop token fires between rows or steps; `decode` returns "nothing".
struct Interrupted {};

/// Throws Interrupted once a stop was requested.
inline void check(const std::stop_token& stop) {
    if (stop.stop_requested()) {
        throw Interrupted{};
    }
}

/// What a reader did, for tests that check "only what was needed was read" (never needed by the app).
struct Stats {
    std::size_t psd_rows_decompressed = 0;  ///< RLE rows unpacked
    int jp2_levels = 0;                     ///< wavelet decomposition levels of the file
    int jp2_decoded_width = 0;              ///< size of the stored resolution that was decoded
    int jp2_decoded_height = 0;
};

/// Decoded RGBA pixels (8 bits per channel, row by row, not premultiplied) and the size of the
/// whole picture they show (smaller than `full_*` when the reader decoded a reduced version).
struct Image {
    std::vector<std::uint8_t> rgba;
    int width = 0;
    int height = 0;
    int full_width = 0;
    int full_height = 0;

    Image() = default;
    Image(std::vector<std::uint8_t> pixels, int w, int h)
        : rgba(std::move(pixels)), width(w), height(h), full_width(w), full_height(h) {}

    /// The pixel at x, y as r, g, b, a.
    std::array<std::uint8_t, 4> pixel(int x, int y) const;
    bool operator==(const Image&) const = default;
};

/// Bytes of an RGBA picture of w x h, or 0 when that is not a size to allocate (zero or negative
/// side, or more than MAX_DECODE_BYTES).
std::uint64_t rgba_bytes(std::int64_t w, std::int64_t h);

/// Scales RGBA pixels down by averaging the source pixels under each target pixel. Stoppable
/// between rows.
std::vector<std::uint8_t> shrink(const std::uint8_t* src, int w, int h, int nw, int nh,
                                 const std::stop_token& stop = {});

/// Shrunk (averaging) so the longer side is at most `max_side`; never enlarged.
Image fit(Image image, int max_side, const std::stop_token& stop = {});

/// The picture turned/mirrored upright for an EXIF orientation (1 or an unknown value: unchanged);
/// `full_width`/`full_height` are swapped for the turned ones. Stoppable.
Image oriented(Image image, int exif_orientation, const std::stop_token& stop = {});

}  // namespace fileem::img
