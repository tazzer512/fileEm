#pragma once
// The few EXIF facts the preview's image information shows (camera, date taken, exposure ...), read from a JPEG's
// Exif segment. Every offset is checked: a damaged or hostile block gives fewer fields, never a crash. No Qt.

#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace fileem::img::exif {

struct Field {
    std::string label;  ///< "Camera", "Date taken", "Exposure", ...
    std::string value;
    bool operator==(const Field&) const = default;
};

/// The fields found, in a fixed order: Camera, Lens, Date taken, Exposure, Aperture, ISO, Focal length, Software.
/// Empty for a file without an Exif segment. `jpeg` may be just the start of the file (the segment is in the first
/// 64 KB after the start markers).
std::vector<Field> fields(std::span<const std::uint8_t> jpeg);

}  // namespace fileem::img::exif
