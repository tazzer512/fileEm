#include "img/qt_decoder.h"

#include <QBuffer>
#include <QIODevice>
#include <QImage>
#include <QImageIOHandler>
#include <QImageReader>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <exception>
#include <string>
#include <utility>

namespace fileem::img {

namespace {

/// A read-only QIODevice over a Source, so files are never copied into memory whole.
class SourceDevice final : public QIODevice {
public:
    explicit SourceDevice(Source& src) : src_(src) {}
    bool isSequential() const override { return false; }
    qint64 size() const override { return static_cast<qint64>(src_.size()); }
    bool seek(qint64 pos) override {
        if (pos < 0 || static_cast<std::uint64_t>(pos) > src_.size()) {
            return false;
        }
        return QIODevice::seek(pos);
    }

protected:
    qint64 readData(char* data, qint64 maxlen) override {
        const std::uint64_t at = static_cast<std::uint64_t>(pos());
        if (at >= src_.size()) {
            return 0;
        }
        const qint64 n = std::min<qint64>(maxlen, static_cast<qint64>(src_.size() - at));
        try {
            src_.read(at, static_cast<std::size_t>(n), reinterpret_cast<std::uint8_t*>(data));
        } catch (...) {
            return -1;
        }
        return n;
    }
    qint64 writeData(const char*, qint64) override { return -1; }

private:
    Source& src_;
};

/// Qt's transformation flags back to the EXIF value they came from.
int exif_of(QImageIOHandler::Transformations t) {
    if (t == QImageIOHandler::TransformationNone)
        return 1;
    if (t == QImageIOHandler::TransformationMirror)
        return 2;
    if (t == QImageIOHandler::TransformationRotate180)
        return 3;
    if (t == QImageIOHandler::TransformationFlip)
        return 4;
    if (t == QImageIOHandler::TransformationFlipAndRotate90)
        return 5;
    if (t == QImageIOHandler::TransformationRotate90)
        return 6;
    if (t == QImageIOHandler::TransformationMirrorAndRotate90)
        return 7;
    if (t == QImageIOHandler::TransformationRotate270)
        return 8;
    return 1;
}

constexpr int kDrawingSide = 2048;  // a drawing's longer side, at most

class QtDecoder final : public CommonDecoder {
public:
    explicit QtDecoder(std::size_t max_drawn = svg_safe::MAX_DRAWN) : max_drawn_(max_drawn) {}

    std::optional<CommonDecoded> decode(Source& source, int max_side) override {
        SourceDevice device(source);
        if (!device.open(QIODevice::ReadOnly)) {
            return std::nullopt;
        }
        QImageReader reader(&device);    // the format comes from the content, not from a name
        const QByteArray format = reader.format();
        if (format.startsWith("svg")) {
            return draw(source, format, max_side);  // before anything else is asked: that would read the drawing
        }
        if (format == "ico" || format == "cur") {
            biggest(reader);
        }
        reader.setAutoTransform(false);  // img applies the orientation itself (and swaps full sizes)
        QSize size = reader.size();
        const QSize full = size;
        if (size.isValid() && max_side > 0 && reader.supportsOption(QImageIOHandler::ScaledSize) &&
            std::max(size.width(), size.height()) > max_side) {
            // decode reduced (JPEG scales while decoding): the limit applies to what is allocated
            // the longer side exactly, the other rounded up: img::fit then rounds like it does for a whole picture
            const double ratio = static_cast<double>(max_side) / std::max(size.width(), size.height());
            size = QSize(std::max(1, static_cast<int>(std::ceil(size.width() * ratio - 1e-9))),
                         std::max(1, static_cast<int>(std::ceil(size.height() * ratio - 1e-9))));
            reader.setScaledSize(size);
        }
        if (size.isValid() && rgba_bytes(size.width(), size.height()) == 0) {
            return std::nullopt;  // the header promises more than we decode: never allocate it
        }
        const int orientation = exif_of(reader.transformation());
        QImage qimage = reader.read();
        if (qimage.isNull() || rgba_bytes(qimage.width(), qimage.height()) == 0) {
            return std::nullopt;
        }
        return pixels_of(qimage, full, orientation);
    }

private:
    static std::optional<CommonDecoded> pixels_of(QImage qimage, const QSize& full, int orientation) {
        qimage = qimage.convertToFormat(QImage::Format_RGBA8888);
        if (qimage.isNull()) {
            return std::nullopt;
        }
        const int w = qimage.width();
        const int h = qimage.height();
        std::vector<std::uint8_t> rgba(static_cast<std::size_t>(w) * static_cast<std::size_t>(h) * 4);
        for (int y = 0; y < h; ++y) {
            std::memcpy(&rgba[static_cast<std::size_t>(y) * static_cast<std::size_t>(w) * 4], qimage.constScanLine(y),
                        static_cast<std::size_t>(w) * 4);
        }
        CommonDecoded out;
        out.image = Image(std::move(rgba), w, h);
        if (full.isValid() && (full.width() != w || full.height() != h)) {
            out.image.full_width = full.width();  // the whole picture's size, as stored
            out.image.full_height = full.height();
        }
        out.orientation = orientation;
        return out;
    }

    /// An icon file holds the same icon at several sizes: the biggest one.
    static void biggest(QImageReader& reader) {
        int best = 0;
        qint64 most = 0;
        for (int i = 0; i < std::min(reader.imageCount(), 64) && reader.jumpToImage(i); ++i) {
            const QSize size = reader.size();
            const qint64 pixels = static_cast<qint64>(size.width()) * size.height();
            if (pixels > most) {
                most = pixels;
                best = i;
            }
        }
        reader.jumpToImage(best);
    }

    /// A drawing has no pixels of its own: drawn as big as asked for, so it is sharp in a big window too.
    std::optional<CommonDecoded> draw(Source& source, const QByteArray& format, int max_side) const {
        if (format != "svg" || source.size() > svg_safe::MAX_BYTES) {
            return std::nullopt;  // (a compressed one, svgz, could unpack to anything)
        }
        std::string text(static_cast<std::size_t>(source.size()), '\0');
        source.read(0, text.size(), reinterpret_cast<std::uint8_t*>(text.data()));
        const auto safe = svg_safe::prepare(text, max_drawn_);
        if (!safe) {
            return std::nullopt;
        }
        QByteArray bytes = QByteArray::fromStdString(*safe);
        QBuffer buffer(&bytes);
        buffer.open(QIODevice::ReadOnly);
        QImageReader reader(&buffer, "svg");
        const QSize size = reader.size();
        if (size.isEmpty()) {
            return std::nullopt;
        }
        const int side = max_side > 0 ? std::min(max_side, kDrawingSide) : kDrawingSide;
        reader.setScaledSize(size.scaled(side, side, Qt::KeepAspectRatio).expandedTo(QSize(1, 1)));
        const QImage image = reader.read();
        return image.isNull() ? std::nullopt : pixels_of(image, size, 1);
    }

    std::size_t max_drawn_;
};

}  // namespace

std::shared_ptr<CommonDecoder> make_qt_decoder() {
    // Qt's own limit (256 MB by default) is raised to ours: the size check above is the real guard
    QImageReader::setAllocationLimit(static_cast<int>(MAX_DECODE_BYTES >> 20));
    return std::make_shared<QtDecoder>();
}

QImage picture_of(std::span<const std::uint8_t> bytes, int max_side, std::size_t max_drawn) {
    try {
        MemSource source(bytes);
        const auto decoded = QtDecoder(max_drawn).decode(source, max_side);
        if (!decoded) {
            return {};
        }
        const Image fitted = fit(decoded->image, max_side);
        const Image image = oriented(fitted, decoded->orientation);
        return QImage(image.rgba.data(), image.width, image.height, image.width * 4, QImage::Format_RGBA8888)
            .convertToFormat(QImage::Format_ARGB32_Premultiplied);
    } catch (const std::exception&) {
        return {};
    }
}

void install_qt_decoder() {
    set_common_decoder(make_qt_decoder());
}

}  // namespace fileem::img
