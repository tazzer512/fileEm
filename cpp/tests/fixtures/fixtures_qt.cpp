#include "fixtures_qt.h"

#include <QBuffer>
#include <algorithm>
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

namespace {

void le32(Bytes& b, std::uint32_t v) {
    for (int i = 0; i < 4; ++i) {
        b.push_back(static_cast<std::uint8_t>(v >> (8 * i)));
    }
}
void le16(Bytes& b, std::uint16_t v) {
    b.push_back(static_cast<std::uint8_t>(v));
    b.push_back(static_cast<std::uint8_t>(v >> 8));
}
void fourcc(Bytes& b, const char* c) {
    b.insert(b.end(), c, c + 4);
}
/// A RIFF chunk: id, little-endian size, data, padded to an even length.
Bytes chunk(const char* id, const Bytes& data) {
    Bytes b;
    fourcc(b, id);
    le32(b, static_cast<std::uint32_t>(data.size()));
    b.insert(b.end(), data.begin(), data.end());
    if (data.size() % 2) {
        b.push_back(0);
    }
    return b;
}
Bytes list(const char* type, const Bytes& content) {
    Bytes data;
    fourcc(data, type);
    data.insert(data.end(), content.begin(), content.end());
    return chunk("LIST", data);
}

}  // namespace

Bytes mjpeg_avi(int w, int h, int fps, const std::vector<std::uint32_t>& colours) {
    const auto frames = static_cast<std::uint32_t>(colours.size());
    std::vector<Bytes> jpegs;
    std::uint32_t biggest = 0;
    for (const std::uint32_t c : colours) {
        QImage image(w, h, QImage::Format_RGB32);
        image.fill(QColor::fromRgb(static_cast<QRgb>(c | 0xff000000u)));
        jpegs.push_back(encode(image, "JPEG", 95));
        biggest = std::max(biggest, static_cast<std::uint32_t>(jpegs.back().size()));
    }
    Bytes avih;
    le32(avih, static_cast<std::uint32_t>(1000000 / fps));  // microseconds per frame
    le32(avih, biggest * static_cast<std::uint32_t>(fps));
    le32(avih, 0);
    le32(avih, 0x10);  // has an index
    le32(avih, frames);
    le32(avih, 0);
    le32(avih, 1);  // streams
    le32(avih, biggest);
    le32(avih, static_cast<std::uint32_t>(w));
    le32(avih, static_cast<std::uint32_t>(h));
    for (int i = 0; i < 4; ++i) {
        le32(avih, 0);
    }
    Bytes strh;
    fourcc(strh, "vids");
    fourcc(strh, "MJPG");
    le32(strh, 0);   // flags
    le16(strh, 0);   // priority
    le16(strh, 0);   // language
    le32(strh, 0);   // initial frames
    le32(strh, 1);   // scale
    le32(strh, static_cast<std::uint32_t>(fps));  // rate: fps / scale
    le32(strh, 0);   // start
    le32(strh, frames);
    le32(strh, biggest);
    le32(strh, 0xffffffffu);  // quality
    le32(strh, 0);   // sample size
    le16(strh, 0);
    le16(strh, 0);
    le16(strh, static_cast<std::uint16_t>(w));
    le16(strh, static_cast<std::uint16_t>(h));
    Bytes strf;  // BITMAPINFOHEADER
    le32(strf, 40);
    le32(strf, static_cast<std::uint32_t>(w));
    le32(strf, static_cast<std::uint32_t>(h));
    le16(strf, 1);
    le16(strf, 24);
    fourcc(strf, "MJPG");
    le32(strf, static_cast<std::uint32_t>(w * h * 3));
    for (int i = 0; i < 4; ++i) {
        le32(strf, 0);
    }
    Bytes strl = chunk("strh", strh);
    const Bytes f = chunk("strf", strf);
    strl.insert(strl.end(), f.begin(), f.end());
    Bytes hdrl = chunk("avih", avih);
    const Bytes l = list("strl", strl);
    hdrl.insert(hdrl.end(), l.begin(), l.end());

    Bytes movi;
    Bytes idx1;
    for (const Bytes& j : jpegs) {
        fourcc(idx1, "00dc");
        le32(idx1, 0x10);  // a key frame
        le32(idx1, static_cast<std::uint32_t>(4 + movi.size()));  // from the "movi" type
        le32(idx1, static_cast<std::uint32_t>(j.size()));
        const Bytes c = chunk("00dc", j);
        movi.insert(movi.end(), c.begin(), c.end());
    }
    Bytes riff;
    fourcc(riff, "AVI ");
    for (const Bytes& part : {list("hdrl", hdrl), list("movi", movi), chunk("idx1", idx1)}) {
        riff.insert(riff.end(), part.begin(), part.end());
    }
    return chunk("RIFF", riff);
}

}  // namespace fileem::fixtures
