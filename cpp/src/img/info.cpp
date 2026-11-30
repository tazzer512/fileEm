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

}  // namespace fileem::img::info
