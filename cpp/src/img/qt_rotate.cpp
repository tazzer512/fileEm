#include "img/qt_rotate.h"

#include <QBuffer>
#include <QByteArray>
#include <QImage>
#include <QImageReader>
#include <QImageWriter>
#include <QTransform>
#include <algorithm>
#include <cctype>
#include <fstream>
#include <stdexcept>
#include <string>

#include "core/fs_util.h"
#include "img/image.h"
#include "img/raw.h"
#include "img/rotate.h"

namespace fileem::img {

namespace {

/// A JPEG bigger than this is not read into memory to change its orientation.
constexpr std::uint64_t MAX_FILE = 256ull << 20;

std::string lower(std::string_view s) {
    std::string out(s);
    std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

bool is_jpeg(const std::string& ext) {
    return ext == "jpg" || ext == "jpeg" || ext == "jpe" || ext == "jfif";
}

std::vector<std::uint8_t> read_all(const std::filesystem::path& file) {
    std::ifstream in(file, std::ios::binary);
    if (!in) {
        throw std::runtime_error("The file can't be read.");
    }
    in.seekg(0, std::ios::end);
    const auto size = static_cast<std::uint64_t>(std::max<std::streamoff>(0, in.tellg()));
    if (size > MAX_FILE) {
        throw std::runtime_error("The file is too large to turn here.");
    }
    in.seekg(0);
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(size));
    if (!in.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(size))) {
        throw std::runtime_error("The file can't be read.");
    }
    return bytes;
}

}  // namespace

bool can_save_rotation(std::string_view extension) {
    const std::string ext = lower(extension);
    return is_jpeg(ext) || ext == "png" || ext == "bmp";
}

std::vector<std::uint8_t> rotated_file(const std::filesystem::path& file, int quarter_turns_cw) {
    std::string ext = lower(fs_util::to_utf8(file.extension()));
    if (!ext.empty()) {
        ext.erase(0, 1);  // the dot
    }
    if (!can_save_rotation(ext)) {
        throw std::runtime_error("Pictures of this type can't be saved turned.");
    }
    const std::vector<std::uint8_t> bytes = read_all(file);
    if (is_jpeg(ext)) {
        const int now = raw::exif_orientation(bytes);
        auto out = rotation::jpeg_with_orientation(bytes, rotation::compose(now, quarter_turns_cw));
        if (!out) {
            throw std::runtime_error("This JPEG's structure can't be changed safely.");
        }
        return std::move(*out);
    }

    QByteArray data(reinterpret_cast<const char*>(bytes.data()), static_cast<qsizetype>(bytes.size()));
    QBuffer in(&data);
    in.open(QIODevice::ReadOnly);
    QImageReader reader(&in, ext == "png" ? "png" : "bmp");
    reader.setAutoTransform(true);  // turned from what the preview shows
    const QSize size = reader.size();
    // 8 bytes a pixel: a 16-bit PNG is read as 16 bits a channel
    if (!size.isValid() || rgba_bytes(size.width(), size.height()) == 0 ||
        static_cast<std::uint64_t>(size.width()) * static_cast<std::uint64_t>(size.height()) * 8 > MAX_DECODE_BYTES) {
        throw std::runtime_error("The picture is too large to turn here.");
    }
    reader.setAllocationLimit(static_cast<int>(MAX_DECODE_BYTES >> 20));
    const QImage image = reader.read();
    if (image.isNull()) {
        throw std::runtime_error("The picture can't be read: " + reader.errorString().toStdString());
    }
    const QImage turned = image.transformed(QTransform().rotate(90.0 * (((quarter_turns_cw % 4) + 4) % 4)));
    QByteArray encoded;
    QBuffer out(&encoded);
    out.open(QIODevice::WriteOnly);
    QImageWriter writer(&out, ext == "png" ? "png" : "bmp");
    if (!writer.write(turned)) {
        throw std::runtime_error("The picture can't be written: " + writer.errorString().toStdString());
    }
    return {encoded.begin(), encoded.end()};
}

}  // namespace fileem::img
