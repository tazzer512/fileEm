#include "img/qt_decoder.h"

#include <QBuffer>
#include <QIODevice>
#include <QImage>
#include <QImageIOHandler>
#include <QImageReader>
#include <algorithm>
#include <cmath>
#include <cstring>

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

class QtDecoder final : public CommonDecoder {
public:
    std::optional<CommonDecoded> decode(Source& source, int max_side) override {
        SourceDevice device(source);
        if (!device.open(QIODevice::ReadOnly)) {
            return std::nullopt;
        }
        QImageReader reader(&device);    // the format comes from the content, not from a name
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
};

}  // namespace

std::shared_ptr<CommonDecoder> make_qt_decoder() {
    // Qt's own limit (256 MB by default) is raised to ours: the size check above is the real guard
    QImageReader::setAllocationLimit(static_cast<int>(MAX_DECODE_BYTES >> 20));
    return std::make_shared<QtDecoder>();
}

void install_qt_decoder() {
    set_common_decoder(make_qt_decoder());
}

}  // namespace fileem::img
