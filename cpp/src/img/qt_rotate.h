#pragma once
// Saving a picture turned in the preview: JPEG keeps its compressed pixels and gets a new EXIF orientation
// (lossless); PNG and BMP are re-encoded turned (both lossless formats). Other formats can't be saved turned.

#include <cstdint>
#include <filesystem>
#include <string_view>
#include <vector>

namespace fileem::img {

/// Whether a picture with this extension (any case) can be saved turned.
bool can_save_rotation(std::string_view extension);

/// The bytes of `file` turned `quarter_turns_cw` clockwise (negative: counter-clockwise). Throws std::runtime_error
/// with a message for people ("This JPEG's structure can't be changed safely", "The picture is too large ...").
/// Reads the file; never writes it.
std::vector<std::uint8_t> rotated_file(const std::filesystem::path& file, int quarter_turns_cw);

}  // namespace fileem::img
