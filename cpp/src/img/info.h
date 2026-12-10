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

/// What the player found out about a music file (zero / empty when unknown; C++ only).
struct AudioFacts {
    std::string title;
    std::string artist;
    std::string album;
    std::string genre;
    int year = 0;
    int track = 0;
    long long duration_ms = 0;
    std::string codec;
    int bit_rate = 0;  ///< bits a second
    int sample_rate = 0;
    int channels = 0;
    // a tracker module's (C++ only; 0 or empty for other music)
    std::string format;   ///< "ProTracker MOD", "OctaMED" ...
    std::string tracker;  ///< the program that saved it
    int tracks = 0;       ///< the module's channels
    int patterns = 0;
    int instruments = 0;
    int samples = 0;
    int subsongs = 0;     ///< songs in the file (a module's subsongs, a SID tune's songs)
    // a C64 SID tune's (C++ only)
    std::string released;  ///< "1986 Thalamus"
    std::string chip;      ///< "MOS 6581"
    std::string clock;     ///< "PAL"
    int song = 0;          ///< the song playing, 1-based (0: not said)
    bool operator==(const AudioFacts&) const = default;
};

/// The information about the music file `entry`: a summary ("MP3 · 3:40 · 320 kbit/s · 8.4 MB") and rows (title,
/// artist, album, year, genre, track, duration, codec, bit rate, sample rate, channels, type, size, modified, folder).
/// A tracker module's rows say its format, tracker, channels, patterns, instruments, samples and subsongs instead of
/// the codec's ("MOD · 2:31 · 4 channels · 120 KB"); a SID tune's its format, release, chip, clock and which of its
/// songs plays ("SID · 14 songs · 4.2 KB").
Info describe_audio(const FileEntry& entry, const AudioFacts& facts);

/// A duration as a player shows it: "0:05", "12:34", "1:02:03" (negative counts as 0).
std::string clock(long long ms);

}  // namespace fileem::img::info
