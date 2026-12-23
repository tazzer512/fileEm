#pragma once
// Which extensions are pictures, and who decodes them. One list for the preview kinds (core) and
// the readers (img). Extensions are lower case.
#include <algorithm>
#include <array>
#include <string_view>

namespace fileem::image_ext {

/// A drawing: made of text, drawn at any size.
inline bool is_drawing(std::string_view e) {
    return e == "svg";
}
inline bool is_common(std::string_view e) {
    return e == "png" || e == "jpg" || e == "jpeg" || e == "gif" || e == "bmp" || e == "webp" || e == "tif" ||
           e == "tiff" || e == "ico" || is_drawing(e);
}
inline bool is_tga(std::string_view e) {
    return e == "tga";
}
inline bool is_psd(std::string_view e) {
    return e == "psd" || e == "psb";
}
inline bool is_raw(std::string_view e) {
    static constexpr std::array<std::string_view, 22> list = {"cr2", "cr3", "nef", "nrw", "arw", "srf", "sr2", "dng",
                                                              "pef", "orf", "rw2", "raf", "srw", "erf", "kdc", "dcr",
                                                              "3fr", "mef", "mos", "iiq", "rwl", "raw"};
    return std::find(list.begin(), list.end(), e) != list.end();
}
inline bool is_jpeg2000(std::string_view e) {
    return e == "jp2" || e == "j2k" || e == "j2c" || e == "jpc" || e == "jpf" || e == "jpx";
}
inline bool is_netpbm(std::string_view e) {
    return e == "ppm" || e == "pgm" || e == "pbm" || e == "pnm";
}

}  // namespace fileem::image_ext
