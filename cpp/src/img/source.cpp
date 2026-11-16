#include "img/source.h"

#include <algorithm>
#include <cstring>
#include <system_error>

#include "img/image.h"

namespace fileem::img {

bool Source::contains(std::uint64_t pos, std::uint64_t len) const {
    const std::uint64_t total = size();
    return pos <= total && len <= total - pos;
}

std::vector<std::uint8_t> Source::bytes(std::uint64_t pos, std::uint64_t len) {
    if (!contains(pos, len)) {
        throw Error("past the end of the file");
    }
    std::vector<std::uint8_t> out(static_cast<std::size_t>(len));
    read(pos, out.size(), out.data());
    return out;
}

FileSource::FileSource(const std::filesystem::path& path) : in_(path, std::ios::binary) {
    if (!in_) {
        throw Error("cannot open the file");
    }
    std::error_code ec;
    const auto n = std::filesystem::file_size(path, ec);
    if (ec) {
        throw Error("cannot read the file size");
    }
    size_ = n;
}

void FileSource::read(std::uint64_t pos, std::size_t len, std::uint8_t* out) {
    if (!contains(pos, len)) {
        throw Error("past the end of the file");
    }
    if (len == 0) {
        return;
    }
    in_.clear();
    in_.seekg(static_cast<std::streamoff>(pos), std::ios::beg);
    in_.read(reinterpret_cast<char*>(out), static_cast<std::streamsize>(len));
    if (static_cast<std::size_t>(in_.gcount()) != len) {
        throw Error("the file ended early");  // it shrank while it was read
    }
}

void MemSource::read(std::uint64_t pos, std::size_t len, std::uint8_t* out) {
    if (!contains(pos, len)) {
        throw Error("past the end of the file");
    }
    if (len > 0) {
        std::memcpy(out, data_.data() + pos, len);
    }
}

}  // namespace fileem::img
