#pragma once
// Targa pictures (TGA): grey, true colour and with a palette, plain or run-length packed. The format has no mark at its
// start, so a file is one by its name; everything the header says is checked. No Qt.
#include <optional>
#include <stop_token>
#include <string_view>

#include "img/image.h"
#include "img/source.h"

namespace fileem::img::tga {

bool is_tga(std::string_view extension);

/// The picture with its longer side at most `max_side`; throws Error for what isn't a Targa picture we can read.
std::optional<Image> read(Source& source, int max_side, const std::stop_token& stop = {});

}  // namespace fileem::img::tga
