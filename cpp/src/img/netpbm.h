#pragma once
// Netpbm images (port of NetpbmReader): PBM (P1 text, P4 binary bitmap), PGM (P2/P5 grey) and PPM
// (P3/P6 colour), 8 or 16 bits per sample. Big images are read with whole-pixel steps (skipped rows
// are only read past), then shrunk to the limit.
#include <filesystem>
#include <optional>
#include <string_view>

#include "img/image.h"
#include "img/source.h"

namespace fileem::img::netpbm {

bool is_netpbm(std::string_view extension);

/// Decodes with the longer side at most `max_side`; nullopt when it isn't a valid (or is a cut off)
/// Netpbm file. Throws img::Interrupted when `stop` fires (checked every row).
std::optional<Image> read(Source& source, int max_side, const std::stop_token& stop = {});
std::optional<Image> read(const std::filesystem::path& path, int max_side, const std::stop_token& stop = {});

}  // namespace fileem::img::netpbm
