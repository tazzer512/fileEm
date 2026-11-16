#pragma once
// Helpers of the image reader tests.
#include <array>
#include <filesystem>
#include <fstream>
#include <string>

#include "fixtures.h"
#include "img/image.h"
#include "temp_dir.h"

namespace fileem::testing {

using Rgba = std::array<std::uint8_t, 4>;

inline std::filesystem::path write_bytes(const std::filesystem::path& dir, const std::string& name,
                                         const fixtures::Bytes& data) {
    const auto p = dir / name;
    std::ofstream out(p, std::ios::binary);
    out.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
    return p;
}

inline fixtures::Bytes read_bytes(const std::filesystem::path& p) {
    std::ifstream in(p, std::ios::binary);
    return fixtures::Bytes(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

inline constexpr Rgba rgb(int r, int g, int b) {
    return {static_cast<std::uint8_t>(r), static_cast<std::uint8_t>(g), static_cast<std::uint8_t>(b), 255};
}

/// A test file from tests/data/jpeg2000, copied into `dir` (OpenJPEG made them; see CPP.md).
inline std::filesystem::path jpeg2000_fixture(const std::filesystem::path& dir, const std::string& name) {
    const auto to = dir / name;
    std::filesystem::copy_file(std::filesystem::path(FILEEM_TEST_DATA) / "jpeg2000" / name, to,
                               std::filesystem::copy_options::overwrite_existing);
    return to;
}

}  // namespace fileem::testing
