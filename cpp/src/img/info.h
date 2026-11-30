#pragma once
// What the preview's image information shows: a summary line ("4032 × 3024 · JPEG · 3.2 MB") and the rows of its
// popup (dimensions, type, size, dates, the EXIF facts). No Qt.

#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include "core/file_entry.h"
#include "img/exif.h"

namespace fileem::img::info {

struct Info {
    std::string summary;
    std::vector<exif::Field> rows;  ///< label, value; in the order shown
    bool operator==(const Info&) const = default;
};

/// How many bytes of the file's start `describe` looks at for EXIF.
inline constexpr std::size_t HEAD_BYTES = 256 * 1024;

/// The information about `entry`, a picture `width` x `height` pixels as shown (upright). `head` is the start of the
/// file (up to HEAD_BYTES; may be empty), read for EXIF (a JPEG, a TIFF or a TIFF-based camera raw).
Info describe(const FileEntry& entry, int width, int height, std::span<const std::uint8_t> head);

/// What the player found out about a video (zero / empty when unknown).
struct VideoFacts {
    int width = 0;
    int height = 0;
    long long duration_ms = 0;
    double frame_rate = 0;
    std::string video_codec;
    std::string audio_codec;
    bool operator==(const VideoFacts&) const = default;
};

/// The information about the video `entry`: a summary ("1920 × 1080 · MP4 · 1:05 · 12.0 MB") and rows (dimensions,
/// duration, frame rate, codecs, type, size, modified, folder).
Info describe_video(const FileEntry& entry, const VideoFacts& facts);

/// A duration as a player shows it: "0:05", "12:34", "1:02:03" (negative counts as 0).
std::string clock(long long ms);

}  // namespace fileem::img::info
