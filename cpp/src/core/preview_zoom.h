#pragma once
// The numbers of the preview's zoom and pan (port of PreviewWindow's arithmetic). No Qt.
#include <string>

#include "core/preview_text.h"

namespace fileem::preview_view {

inline constexpr double MIN_ZOOM = 0.05;
inline constexpr double MAX_ZOOM = 32;
inline constexpr double ZOOM_STEP = 1.25;
/// The text's size at zoom 1, in points.
inline constexpr double TEXT_POINTS = 10;
/// Selection changes within this many milliseconds load only the last one (arrow keys through a folder).
inline constexpr int SETTLE_MS = 120;
/// Images are decoded at most this big (enough to zoom in, bounded in memory); Photoshop, JPEG 2000 and
/// Netpbm at 2048 (a 6000 px JPEG 2000 then decodes its 3000 px level, not all of it).
inline constexpr int MAX_IMAGE_SIDE = 4096;
inline constexpr int MAX_REDUCED_SIDE = 2048;
/// 3D models (3MF) are drawn this big.
inline constexpr int MODEL_SIDE = 1600;

/// The longer side the decoder gets for a kind of file.
int decode_side(preview::Kind kind);

/// Within the zoom limits.
double clamp_zoom(double zoom);
/// One zoom step in (factor 1.25) or out (1 / 1.25), clamped.
double step_zoom(double zoom, bool in);
/// The zoom that shows the whole picture in the viewport: never above 1 (a small picture is not enlarged).
double fit_zoom(double image_w, double image_h, double viewport_w, double viewport_h);

/// What the pane says when a file has nothing to show: "name\ntype[\nsize]\n\nreason".
std::string info_message(const std::string& name, const std::string& type, long long size_bytes, bool directory,
                         const std::string& reason);
/// The reason for a kind of file whose decoder gave nothing ("This raw file has no embedded preview to show.").
std::string no_picture_reason(preview::Kind kind);
/// The text of a truncated file's note: "… (only the first 256 KB is shown)"; with `shown`, that many bytes (the
/// whole file's limit, C++ only: "… (only the first 64 MB is shown)").
std::string truncated_note(std::size_t shown = preview::MAX_TEXT_BYTES);
/// The note at the end of a long text while the rest is read (C++ only): "… (reading the rest of the file)".
std::string reading_note();

}  // namespace fileem::preview_view
