#pragma once
// A small preview of a Photoshop file (PSD, and PSB for big documents) without decoding all of it
// (port of PsdReader). The preview comes from the merged ("composite") image stored after the
// layers: only the rows and columns needed for the asked size are read. Supported: RGB, grayscale/
// duotone, indexed, CMYK and bitmap, 1/8/16 bits, raw or RLE (PackBits). When the composite can't be
// used (ZIP compression, Lab, 32-bit, or a blank composite saved without "maximize compatibility")
// the JPEG thumbnail Photoshop embeds in the image resources is returned instead.
#include <filesystem>
#include <optional>
#include <string_view>
#include <vector>

#include "img/image.h"
#include "img/source.h"

namespace fileem::img::psd {

/// A preview: decoded pixels, or the embedded JPEG's bytes (exactly one of them is set).
struct Preview {
    std::optional<Image> pixels;
    std::vector<std::uint8_t> jpeg;
};

bool is_psd(std::string_view extension);

/// A preview at most `max_side` pixels wide and high, or nullopt when the file has none this
/// reader can use. Throws img::Error for files that are not Photoshop documents (or are cut off
/// before the composite's start) and img::Interrupted when `stop` fires.
std::optional<Preview> read(Source& source, int max_side, const std::stop_token& stop = {}, Stats* stats = nullptr);
std::optional<Preview> read(const std::filesystem::path& path, int max_side, const std::stop_token& stop = {},
                            Stats* stats = nullptr);

}  // namespace fileem::img::psd
