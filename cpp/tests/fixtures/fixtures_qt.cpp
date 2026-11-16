#include "fixtures_qt.h"

#include <QBuffer>
#include <QColor>
#include <QImage>

namespace fileem::fixtures {

namespace {
Bytes encode(const QImage& image, const char* format, int quality) {
    QByteArray bytes;
    QBuffer buffer(&bytes);
    buffer.open(QIODevice::WriteOnly);
    image.save(&buffer, format, quality);
    return Bytes(bytes.begin(), bytes.end());
}
}  // namespace

Bytes jpeg(int w, int h) {
    QImage image(w, h, QImage::Format_RGB32);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            image.setPixel(x, y, x < w / 2 ? qRgb(255, 0, 0) : qRgb(0, 0, 0));
        }
    }
    return encode(image, "JPEG", 95);
}

Bytes png(int w, int h, std::uint8_t r, std::uint8_t g, std::uint8_t b) {
    QImage image(w, h, QImage::Format_RGBA8888);
    image.fill(QColor(r, g, b, 255));
    return encode(image, "PNG", -1);
}

}  // namespace fileem::fixtures
