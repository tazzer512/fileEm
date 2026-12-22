#pragma once
// STL and Wavefront OBJ models for the 3D preview (asked for 2026-12-22): read into model3mf's Model, which the 3D view
// and the still picture draw. Toolkit-free and bounded for damaged files: counts and indexes are checked, coordinates
// that aren't numbers leave their triangle out. Colours, materials and textures aren't read.

#include <cstdint>
#include <optional>
#include <span>
#include <stop_token>
#include <string_view>

#include "core/model3mf.h"

namespace fileem::mesh_files {

/// The most of a model file that is read.
inline constexpr std::size_t MAX_FILE_BYTES = 512u * 1024 * 1024;

/// By extension (lower case).
bool is_stl(std::string_view extension);
bool is_obj(std::string_view extension);

/// An STL file, binary or text. Its corners are joined where they are the same point. nullopt when it holds no
/// triangles; throws std::runtime_error when it is cut short or too big.
std::optional<model3mf::Model> read_stl(std::span<const std::uint8_t> file, std::stop_token stop = {});

/// An OBJ file: its vertices and faces (faces with more than three corners as fans, indexes from the end when
/// negative). Its Y axis points up, as programs write them, and is turned to the view's Z. nullopt when it holds no
/// faces; throws std::runtime_error when it is too big.
std::optional<model3mf::Model> read_obj(std::string_view file, std::stop_token stop = {});

}  // namespace fileem::mesh_files
