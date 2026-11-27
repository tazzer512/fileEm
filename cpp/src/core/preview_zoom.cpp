#include "core/preview_zoom.h"

#include <algorithm>
#include <cmath>

#include "core/formats.h"

namespace fileem::preview_view {

int decode_side(preview::Kind kind) {
    return kind == preview::Kind::Psd || kind == preview::Kind::ImageIo ? MAX_REDUCED_SIDE : MAX_IMAGE_SIDE;
}

double clamp_zoom(double zoom) {
    if (std::isnan(zoom)) {
        return 1;
    }
    return std::max(MIN_ZOOM, std::min(MAX_ZOOM, zoom));
}

double step_zoom(double zoom, bool in) {
    return clamp_zoom(in ? zoom * ZOOM_STEP : zoom / ZOOM_STEP);
}

double fit_zoom(double image_w, double image_h, double viewport_w, double viewport_h) {
    if (image_w <= 0 || image_h <= 0) {
        return 1;
    }
    const double vw = std::max(1.0, viewport_w);
    const double vh = std::max(1.0, viewport_h);
    return std::min(1.0, std::min(vw / image_w, vh / image_h));
}

int pan_step(int direction, int viewport) {
    return static_cast<int>(std::lround(direction * 0.25 * std::max(0, viewport)));
}

std::string info_message(const std::string& name, const std::string& type, long long size_bytes, bool directory,
                         const std::string& reason) {
    const std::string size = directory ? std::string() : "\n" + formats::size(size_bytes);
    return name + "\n" + type + size + "\n\n" + reason;
}

std::string no_picture_reason(preview::Kind kind) {
    switch (kind) {
        case preview::Kind::Psd:
            return "No preview available for this Photoshop file.";
        case preview::Kind::Raw:
            return "This raw file has no embedded preview to show.";
        default:
            return "Cannot show this image.";
    }
}

std::string truncated_note() {
    return "\n\n\xE2\x80\xA6 (only the first " + formats::size(static_cast<std::int64_t>(preview::MAX_TEXT_BYTES)) +
           " is shown)";
}

}  // namespace fileem::preview_view
