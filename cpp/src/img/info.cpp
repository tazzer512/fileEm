#include "img/info.h"

#include <algorithm>
#include <cctype>
#include <charconv>

#include "core/file_types.h"
#include "core/formats.h"
#include "core/fs_util.h"
#include "img/raw.h"

namespace fileem::img::info {

namespace {

/// The format's usual name: "JPEG" for .jpg, "TIFF" for .tif, else the extension in capitals.
std::string format_name(std::string ext) {
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
    if (ext == "JPG" || ext == "JPE" || ext == "JFIF") {
        return "JPEG";
    }
    if (ext == "TIF") {
        return "TIFF";
    }
    return ext;
}

const char* orientation_text(int o) {
    switch (o) {
        case 2:
            return "Mirrored";
        case 3:
            return "Upside down";
        case 4:
            return "Mirrored top to bottom";
        case 5:
            return "Mirrored and turned counter-clockwise";
        case 6:
            return "Turned clockwise";
        case 7:
            return "Mirrored and turned clockwise";
        case 8:
            return "Turned counter-clockwise";
        default:
            return nullptr;
    }
}

bool is_jpeg(const std::string& ext) {
    return ext == "jpg" || ext == "jpeg" || ext == "jpe" || ext == "jfif";
}

}  // namespace

Info describe(const FileEntry& entry, int width, int height, std::span<const std::uint8_t> head) {
    Info out;
    std::string ext = entry.extension();
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    const std::string size_text = formats::size(entry.size());
    const std::string format = format_name(ext);

    std::string pixels;
    if (width > 0 && height > 0) {
        pixels = std::to_string(width) + " × " + std::to_string(height);
        char mp[32];  // never a locale's comma
        const auto end = std::to_chars(mp, mp + sizeof mp, static_cast<double>(width) * height / 1e6,
                                       std::chars_format::fixed, 1);
        out.rows.push_back({"Dimensions", pixels + " pixels (" + std::string(mp, end.ptr) + " megapixels)"});
    }
    out.summary = pixels;
    for (const std::string& part : {format, size_text}) {
        if (!part.empty()) {
            out.summary += (out.summary.empty() ? "" : " · ") + part;
        }
    }

    out.rows.push_back({"Type", file_types::description(ext, file_types::category(ext, false))});
    out.rows.push_back({"File size", formats::size_with_exact(entry.size())});
    if (entry.modified()) {
        out.rows.push_back({"Modified", formats::date_long(entry.modified())});
    }
    if (is_jpeg(ext) && !head.empty()) {
        if (const char* turned = orientation_text(raw::exif_orientation(head))) {
            out.rows.push_back({"Orientation", turned});
        }
    }
    const auto facts = exif::fields(head);  // JPEG, TIFF and the TIFF-based camera raws
    out.rows.insert(out.rows.end(), facts.begin(), facts.end());
    out.rows.push_back({"Folder", fs_util::to_utf8(entry.path().parent_path())});
    return out;
}

std::string clock(long long ms) {
    const long long total = std::max(0LL, ms) / 1000;
    const long long h = total / 3600;
    const long long m = total / 60 % 60;
    const long long sec = total % 60;
    const auto two = [](long long v) { return (v < 10 ? "0" : "") + std::to_string(v); };
    return h > 0 ? std::to_string(h) + ":" + two(m) + ":" + two(sec) : std::to_string(total / 60) + ":" + two(sec);
}

Info describe_video(const FileEntry& entry, const VideoFacts& facts) {
    Info out;
    std::string ext = entry.extension();
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    std::string pixels;
    if (facts.width > 0 && facts.height > 0) {
        pixels = std::to_string(facts.width) + " × " + std::to_string(facts.height);
        out.rows.push_back({"Dimensions", pixels + " pixels"});
    }
    const std::string duration = facts.duration_ms > 0 ? clock(facts.duration_ms) : std::string();
    if (!duration.empty()) {
        out.rows.push_back({"Duration", duration});
    }
    if (facts.frame_rate > 0 && facts.frame_rate < 10000) {
        char buf[32];  // never a locale's comma
        std::string fps(buf, std::to_chars(buf, buf + sizeof buf, facts.frame_rate, std::chars_format::fixed, 2).ptr);
        while (fps.back() == '0') {
            fps.pop_back();
        }
        if (fps.back() == '.') {
            fps.pop_back();
        }
        out.rows.push_back({"Frame rate", fps + " frames per second"});
    }
    if (!facts.video_codec.empty()) {
        out.rows.push_back({"Video codec", facts.video_codec});
    }
    if (!facts.audio_codec.empty()) {
        out.rows.push_back({"Audio codec", facts.audio_codec});
    }
    out.summary = pixels;
    for (const std::string& part : {format_name(ext), duration, formats::size(entry.size())}) {
        if (!part.empty()) {
            out.summary += (out.summary.empty() ? "" : " · ") + part;
        }
    }
    out.rows.push_back({"Type", file_types::description(ext, file_types::category(ext, false))});
    out.rows.push_back({"File size", formats::size_with_exact(entry.size())});
    if (entry.modified()) {
        out.rows.push_back({"Modified", formats::date_long(entry.modified())});
    }
    out.rows.push_back({"Folder", fs_util::to_utf8(entry.path().parent_path())});
    return out;
}

Info describe_audio(const FileEntry& entry, const AudioFacts& facts) {
    Info out;
    std::string ext = entry.extension();
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    const auto add = [&out](const char* label, const std::string& value) {
        if (!value.empty()) {
            out.rows.push_back({label, value});
        }
    };
    add("Title", facts.title);
    add("Artist", facts.artist);
    add("Album", facts.album);
    add("Year", facts.year > 0 ? std::to_string(facts.year) : std::string());
    add("Genre", facts.genre);
    add("Track", facts.track > 0 ? std::to_string(facts.track) : std::string());
    const std::string duration = facts.duration_ms > 0 ? clock(facts.duration_ms) : std::string();
    add("Duration", duration);
    add("Audio codec", facts.codec);
    const std::string bit_rate = facts.bit_rate > 0 ? std::to_string((facts.bit_rate + 500) / 1000) + " kbit/s" : std::string();
    add("Bit rate", bit_rate);
    if (facts.sample_rate > 0) {
        char buf[32];  // never a locale's comma: 44.1 kHz, 48 kHz
        std::string khz(buf, std::to_chars(buf, buf + sizeof buf, facts.sample_rate / 1000.0, std::chars_format::fixed, 1).ptr);
        if (khz.ends_with(".0")) {
            khz.resize(khz.size() - 2);
        }
        add("Sample rate", khz + " kHz");
    }
    add("Channels", facts.channels == 1   ? std::string("Mono")
                    : facts.channels == 2 ? std::string("Stereo")
                    : facts.channels > 2  ? std::to_string(facts.channels) + " channels"
                                          : std::string());
    // a tracker module (C++ only)
    const auto count = [](int n) { return n > 0 ? std::to_string(n) : std::string(); };
    add("Format", facts.format);
    add("Tracker", facts.tracker);
    add("Channels", count(facts.tracks));
    add("Patterns", count(facts.patterns));
    add("Instruments", count(facts.instruments));
    add("Samples", count(facts.samples));
    // a SID tune (C++ only)
    add("Released", facts.released);
    add("SID chip", facts.chip);
    add("Clock", facts.clock);
    if (facts.song > 0 && facts.subsongs > 1) {
        add("Song", std::to_string(facts.song) + " of " + std::to_string(facts.subsongs));
    } else {
        add("Subsongs", facts.subsongs > 1 ? std::to_string(facts.subsongs) : std::string());
    }
    const std::string songs = facts.song > 0 && facts.subsongs > 1 ? std::to_string(facts.subsongs) + " songs"
                                                                     : std::string();
    const std::string tracks = facts.tracks == 1  ? std::string("1 channel")
                               : facts.tracks > 1 ? std::to_string(facts.tracks) + " channels"
                                                  : std::string();
    for (const std::string& part : {format_name(ext), duration, bit_rate, tracks, songs, formats::size(entry.size())}) {
        if (!part.empty()) {
            out.summary += (out.summary.empty() ? "" : " · ") + part;
        }
    }
    out.rows.push_back({"Type", file_types::description(ext, file_types::category(ext, false))});
    out.rows.push_back({"File size", formats::size_with_exact(entry.size())});
    if (entry.modified()) {
        out.rows.push_back({"Modified", formats::date_long(entry.modified())});
    }
    out.rows.push_back({"Folder", fs_util::to_utf8(entry.path().parent_path())});
    return out;
}

}  // namespace fileem::img::info
