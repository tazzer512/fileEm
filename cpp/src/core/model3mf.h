#pragma once
// 3MF models (3D printing) for the preview: the meshes of the package's model parts, placed by its build items
// (components and their transforms, also in other parts: Bambu Studio / PrusaSlicer files), and a shaded picture of
// them. Toolkit-free: the caller reads the package's parts (a ZIP) through `ReadPart`. Bounded for hostile files:
// counts, indexes, nesting and part numbers are checked, nothing grows past the limits below.

#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <stop_token>
#include <string>
#include <vector>

namespace fileem::model3mf {

/// The most bytes read of one model part, and the most triangles / vertices / parts / placed copies kept.
inline constexpr std::size_t MAX_PART_BYTES = 512u * 1024 * 1024;
inline constexpr std::size_t MAX_TRIANGLES = 20'000'000;
inline constexpr std::size_t MAX_VERTICES = 20'000'000;
inline constexpr std::size_t MAX_PARTS = 256;
inline constexpr std::size_t MAX_INSTANCES = 100'000;

/// A part's bytes by its name in the package ("3D/3dmodel.model"), nullopt when there is none.
using ReadPart = std::function<std::optional<std::vector<std::uint8_t>>(const std::string& name)>;

struct Mesh {
    std::vector<float> vertices;           // x, y, z
    std::vector<std::uint32_t> triangles;  // three vertex indexes each
};

/// 3MF's affine transform, row vectors: p' = p * M (m00 m01 m02 / m10 m11 m12 / m20 m21 m22 / m30 m31 m32).
using Transform = std::array<double, 12>;
inline constexpr Transform IDENTITY = {1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0};

struct Instance {
    std::size_t mesh = 0;  // into Model::meshes
    Transform transform = IDENTITY;
};

struct Model {
    std::vector<Mesh> meshes;
    std::vector<Instance> instances;  // what the build places, with its transforms
    std::string unit = "millimeter";
    std::map<std::string, std::string> metadata;  // Title, Designer, Application, ...
    std::size_t triangles() const;               // over all instances
    /// The size of what is placed, in millimetres (x, y, z), nullopt when there is nothing.
    std::optional<std::array<double, 3>> size_mm() const;
};

/// The package's model: its start part (from _rels/.rels, else 3D/3dmodel.model) and the parts it refers to.
/// nullopt when there is no model part or it holds no triangles; throws std::runtime_error when the limits are passed.
std::optional<Model> read(const ReadPart& read_part, std::stop_token stop = {});

/// The model's part name from a _rels/.rels file ("3D/3dmodel.model"), or empty.
std::string start_part(std::string_view rels);

struct Picture {
    int width = 0;
    int height = 0;
    std::vector<std::uint8_t> rgba;  // straight alpha; the background is clear
};

/// A shaded view from the front, right and above, fitted into `side` x `side` pixels (smoothed edges).
Picture render(const Model& model, int side, std::stop_token stop = {});

}  // namespace fileem::model3mf
