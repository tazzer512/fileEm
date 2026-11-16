#pragma once
// Previews of camera raw files (port of RawReader). Raw sensor data needs a full raw developer, but
// cameras embed ready JPEG previews (often full size); this finds them without reading the rest.
// TIFF based raws (Canon CR2, Nikon NEF, Sony ARW, Adobe DNG, Pentax PEF, Olympus ORF, Panasonic
// RW2 ...): JPEGs referenced from any IFD, sub-IFD or RW2's JpgFromRaw tag. Canon CR3 (ISO media
// boxes): the PRVW preview. Fujifilm RAF: the JPEG its header points to. JPEGs a normal decoder
// can't show (lossless raw data also starts with FFD8: SOF3) are skipped.
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

#include "img/source.h"

namespace fileem::img::raw {

/// Camera raw extensions this reader tries (lower case).
bool is_raw(std::string_view extension);

/// An embedded JPEG: its bytes and pixel size, plus the orientation the photo was taken in (EXIF
/// values: 1 = as stored, 3 = upside down, 6 = turn 90 degrees clockwise, 8 = 90 counter-clockwise,
/// 2/4/5/7 mirrored).
struct Preview {
    std::vector<std::uint8_t> jpeg;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    int orientation = 1;
    bool operator==(const Preview&) const = default;
};

/// The smallest embedded JPEG at least `min_side` pixels on its longer side, or the largest one
/// when none is that big; nullopt when the file has none this reader can find. Throws img::Error
/// only when the file can't be read at all; structures that are cut off or damaged give nullopt.
std::optional<Preview> read(Source& source, std::uint32_t min_side);
std::optional<Preview> read(const std::filesystem::path& path, std::uint32_t min_side);

/// The EXIF orientation inside a JPEG (APP1 "Exif"), or 0 when it has none.
int exif_orientation(std::span<const std::uint8_t> jpeg);

}  // namespace fileem::img::raw
