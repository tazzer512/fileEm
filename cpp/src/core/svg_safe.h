#pragma once
// Makes an SVG drawing safe to give to a renderer, or refuses it. Files come from anywhere: a drawing may name other files
// (a renderer would open them, a pipe or a dead mount too), nest or repeat itself millions of times in a few lines, or
// carry another drawing as a picture. Toolkit-free; bounded by the input.
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

namespace fileem::svg_safe {

inline constexpr std::size_t MAX_BYTES = 16u * 1024 * 1024;
/// Elements drawn, with everything that is used more than once counted each time.
inline constexpr std::size_t MAX_DRAWN = 400'000;
inline constexpr std::size_t MAX_DEPTH = 200;

/// The drawing with every link to something outside it blanked (pictures inside it as PNG, JPEG, GIF or WebP data stay);
/// nullopt when it isn't an SVG, is too big, too deep or repeats too much.
std::optional<std::string> prepare(std::string_view svg, std::size_t max_drawn = MAX_DRAWN);

}  // namespace fileem::svg_safe
