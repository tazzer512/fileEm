#pragma once
// Turning a picture a quarter at a time and keeping it: the EXIF orientation algebra and the lossless way for JPEG
// (only the orientation tag changes; the compressed pixels stay as they are). No Qt.

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace fileem::img::rotation {

/// The EXIF orientation (1-8) that shows a picture stored with `orientation` turned a further `quarter_turns_cw`
/// clockwise (negative: counter-clockwise). 0 or an unknown value counts as 1 (upright).
int compose(int orientation, int quarter_turns_cw);

/// The JPEG with its EXIF orientation set to `orientation` (1-8): the tag is changed in place, added to an IFD0
/// without one (IFD0 is rewritten at the end of the Exif block, so no other offset moves), or a small Exif block is
/// added when the file has none. nullopt when the bytes are not a JPEG this can change safely (damaged structure, an
/// Exif block that would grow past a segment's 64 KB).
std::optional<std::vector<std::uint8_t>> jpeg_with_orientation(std::span<const std::uint8_t> jpeg, int orientation);

}  // namespace fileem::img::rotation
