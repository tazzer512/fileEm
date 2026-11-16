#pragma once
// The Qt side of img: PNG, JPEG, GIF, BMP (and whatever Qt's plugins add) through QImageReader,
// behind img::CommonDecoder. Install it once at start-up with install_qt_decoder().
#include <memory>

#include "img/decode.h"

namespace fileem::img {

std::shared_ptr<CommonDecoder> make_qt_decoder();

/// set_common_decoder(make_qt_decoder()).
void install_qt_decoder();

}  // namespace fileem::img
