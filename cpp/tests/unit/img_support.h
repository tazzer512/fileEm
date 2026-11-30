#pragma once
// Helpers of the image reader tests.
#include <algorithm>
#include <array>
#include <filesystem>
#include <fstream>
#include <string>

#include "fixtures.h"
#include "img/image.h"
#include "img/source.h"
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

/// A Source over `data` followed by zeros up to `size` bytes (a huge file without the disk space),
/// that remembers how much was read: the largest single read and the total.
class CountingSource final : public img::Source {
public:
    explicit CountingSource(fixtures::Bytes data, std::uint64_t size = 0)
        : data_(std::move(data)), size_(std::max<std::uint64_t>(size, data_.size())) {}
    std::uint64_t size() const override { return size_; }
    void read(std::uint64_t pos, std::size_t len, std::uint8_t* out) override {
        if (!contains(pos, len)) {
            throw img::Error("past the end");
        }
        largest = std::max<std::uint64_t>(largest, len);
        total += len;
        const std::size_t real =
            pos < data_.size() ? static_cast<std::size_t>(std::min<std::uint64_t>(len, data_.size() - pos)) : 0;
        if (real > 0) {
            std::copy_n(data_.begin() + static_cast<std::ptrdiff_t>(pos), real, out);
        }
        std::fill_n(out + real, len - real, std::uint8_t{0});
    }
    std::uint64_t largest = 0;
    std::uint64_t total = 0;

private:
    fixtures::Bytes data_;
    std::uint64_t size_;
};

}  // namespace fileem::testing
