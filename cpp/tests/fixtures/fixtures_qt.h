#pragma once
// Fixtures that need a real encoder (Qt): JPEGs and PNGs.
#include "fixtures.h"

namespace fileem::fixtures {

/// A real baseline JPEG of w x h: the left half red, the rest black, so a turned image can be told apart.
Bytes jpeg(int w, int h);
/// A PNG of one colour.
Bytes png(int w, int h, std::uint8_t r, std::uint8_t g, std::uint8_t b);

}  // namespace fileem::fixtures
