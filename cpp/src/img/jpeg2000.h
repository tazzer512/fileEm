#pragma once
// JPEG 2000 (.jp2, .j2k and the other variants) with OpenJPEG (the Java app used jai-imageio). The
// format stores the picture at several resolutions, each half the next; decoding the smallest one
// at least the asked size skips most of the work. Grey images keep their stored values (Java's
// getRGB brightened them).
#include <filesystem>
#include <optional>
#include <string_view>

#include "img/image.h"
#include "img/source.h"

namespace fileem::img::jpeg2000 {

bool is_jpeg2000(std::string_view extension);

/// Decodes with the longer side at most `max_side` (never enlarged); nullopt when it isn't a
/// JPEG 2000 image, can't be decoded, or would take more than MAX_DECODE_PIXELS (checked from the
/// header before anything is allocated). A stop is only noticed before and after OpenJPEG runs
/// (it has no cancel hook) and while the pixels are converted.
std::optional<Image> read(Source& source, int max_side, const std::stop_token& stop = {}, Stats* stats = nullptr);
std::optional<Image> read(const std::filesystem::path& path, int max_side, const std::stop_token& stop = {},
                          Stats* stats = nullptr);

/// The number of wavelet decomposition levels (resolutions minus one) from the codestream's
/// header, or 0 when it can't be read.
int decomposition_levels(Source& source);
int decomposition_levels(const std::filesystem::path& path);

}  // namespace fileem::img::jpeg2000
