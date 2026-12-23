#pragma once
// The Qt side of img: PNG, JPEG, GIF, BMP (and whatever Qt's plugins add) through QImageReader,
// behind img::CommonDecoder. Install it once at start-up with install_qt_decoder().
#include <QImage>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>

#include "core/svg_safe.h"
#include "img/decode.h"

namespace fileem::img {

std::shared_ptr<CommonDecoder> make_qt_decoder();

/// set_common_decoder(make_qt_decoder()).
void install_qt_decoder();

/// A picture from bytes that come out of another file (an archive, a document), whatever they are by their content; null
/// when they are none. Use this, never QImage::fromData: a drawing (SVG) there may open files and take forever.
/// `max_side`: the longer side is at most this. `max_drawn`: refuses drawings with more elements.
QImage picture_of(std::span<const std::uint8_t> bytes, int max_side, std::size_t max_drawn = svg_safe::MAX_DRAWN);

}  // namespace fileem::img
