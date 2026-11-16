#pragma once
// Random access to the bytes of a picture file (or a byte buffer, for the fuzz targets and for JPEGs
// embedded in other files). Every read is checked against the size first, so a lying offset or
// length can never make a reader allocate or read past the end.
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <memory>
#include <span>
#include <vector>

namespace fileem::img {

class Source {
public:
    virtual ~Source() = default;
    /// Size in bytes.
    virtual std::uint64_t size() const = 0;
    /// Reads exactly `len` bytes at `pos` into `out`; throws img::Error past the end.
    virtual void read(std::uint64_t pos, std::size_t len, std::uint8_t* out) = 0;

    /// `len` bytes at `pos`; the size is checked before anything is allocated.
    std::vector<std::uint8_t> bytes(std::uint64_t pos, std::uint64_t len);
    /// True when [pos, pos + len) lies inside the source.
    bool contains(std::uint64_t pos, std::uint64_t len) const;
};

class FileSource final : public Source {
public:
    /// Throws img::Error when the file can't be opened.
    explicit FileSource(const std::filesystem::path& path);
    std::uint64_t size() const override { return size_; }
    void read(std::uint64_t pos, std::size_t len, std::uint8_t* out) override;

private:
    std::ifstream in_;
    std::uint64_t size_ = 0;
};

/// A view of bytes that outlive it.
class MemSource final : public Source {
public:
    explicit MemSource(std::span<const std::uint8_t> data) : data_(data) {}
    std::uint64_t size() const override { return data_.size(); }
    void read(std::uint64_t pos, std::size_t len, std::uint8_t* out) override;

private:
    std::span<const std::uint8_t> data_;
};

inline std::uint16_t be16(const std::uint8_t* b) {
    return static_cast<std::uint16_t>(b[0] << 8 | b[1]);
}
inline std::uint32_t be32(const std::uint8_t* b) {
    return static_cast<std::uint32_t>(b[0]) << 24 | static_cast<std::uint32_t>(b[1]) << 16 |
           static_cast<std::uint32_t>(b[2]) << 8 | b[3];
}
inline std::uint64_t be64(const std::uint8_t* b) {
    return static_cast<std::uint64_t>(be32(b)) << 32 | be32(b + 4);
}

}  // namespace fileem::img
