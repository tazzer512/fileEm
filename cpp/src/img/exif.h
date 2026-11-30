#pragma once
// The EXIF facts the preview's image information shows (camera, date taken, the camera settings ...), read from a
// JPEG's Exif segment or a TIFF-based file (TIFF, most camera raws). Every offset is checked: a damaged or hostile block gives fewer fields, never a crash. No Qt.

#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace fileem::img::exif {

struct Field {
    std::string label;  ///< "Camera", "Date taken", "Shutter speed", ...
    std::string value;
    bool operator==(const Field&) const = default;
};

/// The fields found, in a fixed order: Camera, Lens, Date taken, Shutter speed, Aperture, ISO, Exposure compensation,
/// Focal length, Exposure program, Metering, Flash, White balance, Software. Empty for a file without EXIF. `file`
/// may be just the start of the file (a JPEG's segment is in the first 64 KB after the start markers; a raw's IFDs
/// usually are near its start).
std::vector<Field> fields(std::span<const std::uint8_t> file);

}  // namespace fileem::img::exif
