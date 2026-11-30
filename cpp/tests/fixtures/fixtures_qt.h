#pragma once
// Fixtures that need a real encoder (Qt): JPEGs, PNGs and a Motion-JPEG video.
#include <vector>

#include "fixtures.h"

namespace fileem::fixtures {

/// A real baseline JPEG of w x h: the left half red, the rest black, so a turned image can be told apart.
Bytes jpeg(int w, int h);
/// A PNG of one colour.
Bytes png(int w, int h, std::uint8_t r, std::uint8_t g, std::uint8_t b);
/// A Motion-JPEG AVI video of w x h at `fps` frames a second: one frame per colour (0xRRGGBB), each frame one colour.
/// FFmpeg plays it everywhere, so tests need no video files and no encoder.
Bytes mjpeg_avi(int w, int h, int fps, const std::vector<std::uint32_t>& colours);

}  // namespace fileem::fixtures
