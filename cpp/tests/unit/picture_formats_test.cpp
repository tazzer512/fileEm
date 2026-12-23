// The pictures Qt's plugins read (WebP, TIFF, ICO, TGA, SVG) and moving ones (GIF), decoded by img.
#include <QBuffer>
#include <QImage>
#include <QImageWriter>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <fstream>
#include <string>

#include "../fixtures/fixtures_qt.h"
#include "core/preview_text.h"
#include "img/animation.h"
#include "img/decode.h"
#include "img/qt_decoder.h"
#include "qt_app.h"
#include "temp_dir.h"

#include <sys/stat.h>

using namespace fileem;
using fileem::testing::TempDir;
namespace fs = std::filesystem;

namespace {

fixtures::Bytes written(const char* format, int w, int h, QRgb colour) {
    QImage image(w, h, QImage::Format_RGB32);
    image.fill(colour);
    for (int x = 0; x < w; ++x) {
        image.setPixel(x, 0, qRgb(x * 5, 255 - x * 3, x * x % 256));  // (Qt reads no WebP of less than 40 bytes)
    }
    QByteArray bytes;
    QBuffer buffer(&bytes);
    buffer.open(QIODevice::WriteOnly);
    QImageWriter writer(&buffer, format);
    writer.setQuality(100);
    INFO(format << ": " << writer.errorString().toStdString());
    REQUIRE(writer.write(image));
    return {bytes.begin(), bytes.end()};
}

fs::path put(const fs::path& p, const fixtures::Bytes& bytes) {
    std::ofstream(p, std::ios::binary).write(reinterpret_cast<const char*>(bytes.data()),
                                             static_cast<std::streamsize>(bytes.size()));
    return p;
}

fixtures::Bytes bytes_of(const std::string& s) {
    return {s.begin(), s.end()};
}

bool near(const std::array<std::uint8_t, 4>& pixel, int r, int g, int b) {
    return std::abs(pixel[0] - r) < 12 && std::abs(pixel[1] - g) < 12 && std::abs(pixel[2] - b) < 12;
}

const std::string kDrawing = R"(<svg xmlns="http://www.w3.org/2000/svg" width="20" height="10">
<rect width="20" height="10" fill="#1080f0"/></svg>)";

}  // namespace

TEST_CASE("WebP, TIFF, ICO and TGA pictures decode, and count as pictures", "[img][formats][qt]") {
    testing::qt_app();
    img::install_qt_decoder();
    TempDir tmp;
    for (const char* ext : {"webp", "tif", "tiff", "ico", "svg"}) {
        CHECK(preview::kind_of(ext, false) == preview::Kind::Image);
        CHECK(img::format_of(ext) == img::Format::Common);
    }
    const auto check = [&](const std::string& name, const fixtures::Bytes& bytes) {
        INFO(name);
        const auto p = img::decode(put(tmp.path() / name, bytes), 512);
        REQUIRE(p.has_value());
        CHECK(p->width == 40);
        CHECK(p->height == 30);
        CHECK(near(p->pixel(20, 15), 200, 60, 20));
    };
    check("a.webp", written("webp", 40, 30, qRgb(200, 60, 20)));
    check("a.tiff", written("tiff", 40, 30, qRgb(200, 60, 20)));
    // an icon at its biggest size, wherever that is in the file
    const auto icon = img::decode(put(tmp.path() / "a.ico", fixtures::ico({{16, fixtures::png(16, 16, 255, 0, 0)},
                                                                           {64, fixtures::png(64, 64, 0, 255, 0)},
                                                                           {32, fixtures::png(32, 32, 0, 0, 255)}})), 512);
    REQUIRE(icon.has_value());
    CHECK(icon->width == 64);
    CHECK(near(icon->pixel(30, 30), 0, 255, 0));
}

TEST_CASE("Targa pictures, plain and packed; damaged ones are refused", "[img][formats][tga]") {
    CHECK(preview::kind_of("tga", false) == preview::Kind::Image);
    CHECK(img::format_of("TGA") == img::Format::Tga);
    const auto decode = [](const fixtures::Bytes& bytes, int side = 512) {
        img::MemSource source(bytes);
        return img::decode(source, "tga", side);
    };
    for (const bool packed : {false, true}) {
        const auto whole = fixtures::tga(40, 30, 0xc83c14, packed);
        const auto p = decode(whole);
        REQUIRE(p.has_value());
        CHECK(p->width == 40);
        CHECK(p->height == 30);
        CHECK(p->pixel(20, 3) == std::array<std::uint8_t, 4>{200, 60, 20, 255});
        CHECK(p->pixel(20, 25) == std::array<std::uint8_t, 4>{0, 0, 0, 255});
        CHECK(decode(whole, 20)->width == 20);
        for (std::size_t n = 0; n < whole.size(); ++n) {
            CHECK_FALSE(decode({whole.begin(), whole.begin() + static_cast<std::ptrdiff_t>(n)}).has_value());
        }
    }
    // a palette of two colours, right to left, from the top
    fixtures::Bytes indexed{0, 1, 1, 0, 0, 2, 0, 24, 0, 0, 0, 0, 2, 0, 1, 0, 8, 0x30, 0, 0, 255, 255, 0, 0, 0, 1};
    auto p = decode(indexed);
    REQUIRE(p.has_value());
    CHECK(p->pixel(1, 0) == std::array<std::uint8_t, 4>{255, 0, 0, 255});
    CHECK(p->pixel(0, 0) == std::array<std::uint8_t, 4>{0, 0, 255, 255});
    indexed.back() = 9;  // no such colour
    p = decode(indexed);
    REQUIRE(p.has_value());
    CHECK(p->pixel(0, 0) == std::array<std::uint8_t, 4>{0, 0, 0, 255});
    // a size nobody can hold, in a small file
    fixtures::Bytes liar = fixtures::tga(4, 4, 1, true);
    liar[12] = liar[13] = liar[14] = liar[15] = 0xff;
    CHECK_FALSE(decode(liar).has_value());
}

TEST_CASE("an SVG is drawn as big as asked for; its size is the drawing's own", "[img][formats][svg][qt]") {
    testing::qt_app();
    img::install_qt_decoder();
    TempDir tmp;
    const auto p = img::decode(put(tmp.path() / "a.svg", bytes_of(kDrawing)), 600);
    REQUIRE(p.has_value());
    CHECK(p->width == 600);
    CHECK(p->height == 300);
    CHECK(p->full_width == 20);
    CHECK(p->full_height == 10);
    CHECK(near(p->pixel(599, 299), 0x10, 0x80, 0xf0));
    CHECK_FALSE(img::decode(put(tmp.path() / "bad.svg", bytes_of("<svg><rect")), 600).has_value());
}

TEST_CASE("a drawing never opens another file, whatever the drawing's file is called", "[img][formats][svg][hang][qt]") {
    testing::qt_app();
    img::install_qt_decoder();
    TempDir tmp;
    // a pipe nobody writes to: opening it waits forever
    const fs::path pipe = tmp.path() / "pipe.png";
    REQUIRE(::mkfifo(pipe.c_str(), 0600) == 0);
    put(tmp.path() / "red.png", fixtures::png(10, 10, 255, 0, 0));
    for (const std::string& link : {pipe.string(), (tmp.path() / "red.png").string(), "file://" + pipe.string()}) {
        const auto bytes = bytes_of(R"(<svg xmlns="http://www.w3.org/2000/svg" width="20" height="20"><rect width="20" height="20")"
                                    R"( fill="#ffffff"/><image width="20" height="20" href=")" + link + R"("/></svg>)");
        for (const char* name : {"a.svg", "a.png"}) {
            const auto p = img::decode(put(tmp.path() / name, bytes), 100);
            REQUIRE(p.has_value());
            CHECK(near(p->pixel(50, 50), 255, 255, 255));
        }
        CHECK(img::picture_of(bytes, 100).pixelColor(50, 50) == QColor(Qt::white));
    }
    // Qt opens the style sheet an instruction names
    const auto styled = bytes_of("<?xml-stylesheet type=\"text/css\" href=\"" + pipe.string() + "\"?>" + kDrawing);
    CHECK(img::picture_of(styled, 100).pixelColor(99, 49) == QColor(0x10, 0x80, 0xf0));
    CHECK(img::picture_of(bytes_of(kDrawing), 100, 1).isNull());  // more than it may draw
    CHECK(img::picture_of(bytes_of("no picture"), 100).isNull());
}

TEST_CASE("a moving picture's frames come in turn, as long as they say, and start over", "[img][formats][animation][qt]") {
    testing::qt_app();
    const auto bytes = [](const fixtures::Bytes& b) {
        return QByteArray(reinterpret_cast<const char*>(b.data()), static_cast<qsizetype>(b.size()));
    };
    const std::vector<std::uint32_t> colours{0xff0000, 0x00ff00, 0x0000ff};
    const QByteArray always = bytes(fixtures::gif(30, 20, colours, 5));
    CHECK(img::Animation::moves(always));
    CHECK_FALSE(img::Animation::moves(bytes(fixtures::gif(30, 20, {0xff0000}, 5))));
    CHECK_FALSE(img::Animation::moves(bytes(fixtures::png(8, 8, 1, 2, 3))));
    CHECK_FALSE(img::Animation::moves(QByteArray("GIF89a")));
    CHECK_FALSE(img::Animation::moves(QByteArray()));
    img::Animation a(always, QSize(15, 10));
    std::size_t at = 0;
    for (const int most : {2, 4, 1, 5}) {
        const auto frames = a.next(most);
        REQUIRE(frames.size() == static_cast<std::size_t>(most));
        for (const auto& f : frames) {
            CHECK(f.image.size() == QSize(15, 10));
            CHECK((f.image.pixel(7, 5) & 0xffffff) == colours[at++ % 3]);
            CHECK(f.ms == 50);
        }
    }
    img::Animation once(bytes(fixtures::gif(30, 20, colours, 0, -1)), QSize(30, 20));
    const auto frames = once.next(100);
    CHECK(frames.size() == 3);
    CHECK(frames.at(0).ms == 100);  // it says 0: as web browsers do
    CHECK(once.next(100).empty());
    img::Animation twice(bytes(fixtures::gif(30, 20, colours, 5, 1)), QSize(30, 20));
    CHECK(twice.next(100).size() == 6);
    // cut anywhere: no crash, no endless loop
    for (qsizetype n = 0; n < always.size(); n += 7) {
        img::Animation cut(always.left(n), QSize(30, 20));
        CHECK(cut.next(20).size() <= 20);
    }
}
