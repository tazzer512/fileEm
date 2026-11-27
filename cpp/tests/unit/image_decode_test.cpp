// img::decode end to end: the Qt adapter, the formats' glue, limits, orientation, stop and the
// "a decoder crash costs one picture" rule (tests of the Rust images/mod.rs and psd/raw glue).
#include <QImage>
#include <catch2/catch_test_macros.hpp>

#include "fixtures_qt.h"
#include "img/decode.h"
#include "img/qt_decoder.h"
#include "img_support.h"
#include "qt_app.h"

using namespace fileem;
using namespace fileem::fixtures;
using namespace fileem::testing;
namespace fs = std::filesystem;

namespace {

void with_qt() {
    qt_app();
    img::install_qt_decoder();
}

}  // namespace

TEST_CASE("common images shrink, are never enlarged and damaged ones give nothing", "[img][decode][qt]") {
    with_qt();
    TempDir dir;
    const auto big = write_bytes(dir.path(), "big.png", png(400, 200, 200, 30, 30));
    const auto p = img::decode(big, 96);
    REQUIRE(p.has_value());
    CHECK(p->width == 96);
    CHECK(p->height == 48);
    CHECK(p->full_width == 400);
    CHECK(p->full_height == 200);
    const auto small = img::decode(write_bytes(dir.path(), "small.png", png(20, 10, 1, 2, 3)), 96);
    REQUIRE(small.has_value());
    CHECK(small->width == 20);  // never enlarged
    CHECK(small->pixel(0, 0) == rgb(1, 2, 3));
    CHECK(!img::decode(write_bytes(dir.path(), "broken.png", text("not a png")), 96));
    CHECK(!img::decode(dir.path() / "missing.png", 96));
    // the format comes from the content, not the name
    const auto liar = img::decode(write_bytes(dir.path(), "liar.txt", png(8, 8, 9, 9, 9)), 96);
    REQUIRE(liar.has_value());
    CHECK(liar->pixel(0, 0) == rgb(9, 9, 9));
}

TEST_CASE("headers promising huge images give nothing instead of allocating them", "[img][decode][qt]") {
    with_qt();
    TempDir dir;
    CHECK(!img::decode(write_bytes(dir.path(), "huge.png", png_claiming(1'000'000, 1'000'000)), 96));
    CHECK(!img::decode(write_bytes(dir.path(), "huge.bmp", bmp_claiming(1'000'000, 1'000'000)), 4096));
    // a real PNG built the same way still decodes
    const auto ok = img::decode(write_bytes(dir.path(), "ok.png", png_claiming(1, 1)), 96);
    REQUIRE(ok.has_value());
    CHECK(ok->pixel(0, 0) == Rgba{1, 2, 3, 255});
}

TEST_CASE("thumbnails of ordinary JPEGs follow their EXIF orientation", "[img][decode][qt]") {
    with_qt();
    TempDir dir;
    // a photo taken with the camera on its side: 90 x 60 stored, shown 60 x 90
    const auto photo = write_bytes(dir.path(), "photo.jpg", with_exif_orientation(jpeg(90, 60), 6));
    const auto p = img::decode(photo, 200);
    REQUIRE(p.has_value());
    CHECK(p->width == 60);
    CHECK(p->height == 90);
    CHECK(p->full_width == 60);
    CHECK(p->full_height == 90);
    CHECK(p->pixel(30, 5)[0] > 200);  // the red left half is on top now
    CHECK(p->pixel(30, 85)[0] < 50);
    const auto small = img::decode(photo, 40);
    REQUIRE(small.has_value());
    CHECK(small->width == 27);
    CHECK(small->height == 40);
    CHECK(small->full_height == 90);
}

TEST_CASE("every EXIF orientation turns a JPEG upright", "[img][decode][qt]") {
    with_qt();
    TempDir dir;
    for (int o = 1; o <= 8; ++o) {
        INFO("orientation " << o);
        const auto f = write_bytes(dir.path(), "o" + std::to_string(o) + ".jpg",
                                   with_exif_orientation(jpeg(60, 40), static_cast<std::uint16_t>(o)));
        const auto p = img::decode(f, 200);
        REQUIRE(p.has_value());
        const bool swapped = o >= 5;
        CHECK(p->width == (swapped ? 40 : 60));
        CHECK(p->height == (swapped ? 60 : 40));
    }
    // orientation 6: the red left half ends up on top; 8: at the bottom; 3: on the right
    const auto up = [&](int o) {
        return *img::decode(write_bytes(dir.path(), "r" + std::to_string(o) + ".jpg",
                                        with_exif_orientation(jpeg(60, 40), static_cast<std::uint16_t>(o))),
                            200);
    };
    CHECK(up(6).pixel(20, 5)[0] > 200);
    CHECK(up(6).pixel(20, 55)[0] < 60);
    CHECK(up(8).pixel(20, 55)[0] > 200);
    CHECK(up(8).pixel(20, 5)[0] < 60);
    CHECK(up(3).pixel(55, 20)[0] > 200);
    CHECK(up(3).pixel(5, 20)[0] < 60);
}

TEST_CASE("raw files decode upright and shrunk", "[img][decode][qt]") {
    with_qt();
    TempDir dir;
    // turned 90 degrees clockwise: the red left half ends up on top
    const auto f = write_bytes(dir.path(), "IMG_2.CR2", cr2(jpeg(200, 150), jpeg(40, 30), 6));
    const auto p = img::decode(f, 64);
    REQUIRE(p.has_value());
    CHECK(p->width == 48);  // the 200 x 150 preview: the thumbnail is too small
    CHECK(p->height == 64);
    CHECK(p->pixel(24, 4)[0] > 200);
    CHECK(p->pixel(24, 60)[0] < 50);
    // Canon CR3 with orientation 8 (turn counter-clockwise): the red half ends up at the bottom
    const auto cr = img::decode(write_bytes(dir.path(), "a.cr3", cr3(jpeg(160, 120), 8)), 200);
    REQUIRE(cr.has_value());
    CHECK(cr->width == 120);
    CHECK(cr->height == 160);
    CHECK(cr->pixel(60, 150)[0] > 200);
    CHECK(cr->pixel(60, 10)[0] < 50);
    // RAF: the orientation of the embedded JPEG's own EXIF
    const auto raf_img =
        img::decode(write_bytes(dir.path(), "a.raf", raf(with_exif_orientation(jpeg(90, 60), 6))), 200);
    REQUIRE(raf_img.has_value());
    CHECK(raf_img->width == 60);
    CHECK(raf_img->height == 90);
}

TEST_CASE("a Photoshop file without a composite decodes its embedded JPEG thumbnail", "[img][decode][qt]") {
    with_qt();
    TempDir dir;
    Psd zip;
    zip.width = 2;
    zip.height = 2;
    zip.compression = 2;
    zip.planes = {Bytes(4, 0), Bytes(4, 0), Bytes(4, 0)};
    zip.resources = psd_jpeg_thumbnail(jpeg(16, 8));
    const auto p = img::decode(write_bytes(dir.path(), "zip.psd", psd(zip)), 64);
    REQUIRE(p.has_value());
    CHECK(p->width == 16);
    CHECK(p->height == 8);
    CHECK(p->pixel(2, 4)[0] > 200);
}

TEST_CASE("a Photoshop file claiming 300000 x 300000 px decodes to nothing without allocating it",
          "[img][decode][qt]") {
    with_qt();
    TempDir dir;
    Psd d;
    d.version = 2;
    d.width = 300000;
    d.height = 300000;
    d.compression = 1;
    d.planes = {Bytes{1}, Bytes{1}, Bytes{1}};
    CHECK(!img::decode(write_bytes(dir.path(), "claim.psb", psd(d)), 100));
    CHECK(!img::decode(write_bytes(dir.path(), "claim2.psb", psd(d)), 1'000'000));  // and no limit tricks
    d.version = 1;
    CHECK(!img::decode(write_bytes(dir.path(), "claim.psd", psd(d)), 100));
}

TEST_CASE("a Netpbm header claiming 100000 x 100000 px decodes to nothing without allocating it", "[img][decode]") {
    TempDir dir;
    CHECK(!img::decode(write_bytes(dir.path(), "claim.ppm", text("P6\n100000 100000\n255\n")), 100));
    CHECK(!img::decode(write_bytes(dir.path(), "claim2.ppm", text("P6\n100000 100000\n255\n")), 1'000'000));
    CHECK(!img::decode(write_bytes(dir.path(), "claim.pgm", text("P2\n100000 100000\n255\n1 2 3")), 100));
}

namespace {
class ThrowingDecoder final : public img::CommonDecoder {
public:
    std::optional<img::CommonDecoded> decode(img::Source&, int) override { throw std::bad_alloc(); }
};
class WrongDecoder final : public img::CommonDecoder {
public:
    std::optional<img::CommonDecoded> decode(img::Source&, int) override { throw 42; }
};
}  // namespace

TEST_CASE("a decoder that fails internally costs one picture, not the app", "[img][decode]") {
    TempDir dir;
    const auto f = write_bytes(dir.path(), "x.png", text("whatever"));
    const auto saved = img::common_decoder();
    img::set_common_decoder(std::make_shared<ThrowingDecoder>());
    CHECK(!img::decode(f, 96));
    img::set_common_decoder(std::make_shared<WrongDecoder>());
    CHECK(!img::decode(f, 96));
    img::set_common_decoder(saved);
}

TEST_CASE("a set stop token gives nothing", "[img][decode][qt]") {
    with_qt();
    TempDir dir;
    const auto f = write_bytes(dir.path(), "x.png", png(10, 10, 1, 1, 1));
    std::stop_source stop;
    stop.request_stop();
    CHECK(!img::decode(f, 96, stop.get_token()));
    CHECK(img::decode(f, 96).has_value());
}

TEST_CASE("image formats by extension", "[img][decode]") {
    CHECK(img::format_of("PNG") == img::Format::Common);
    CHECK(img::format_of("psb") == img::Format::Psd);
    CHECK(img::format_of("CR2") == img::Format::Raw);
    CHECK(img::format_of("j2k") == img::Format::Jpeg2000);
    CHECK(img::format_of("pnm") == img::Format::Netpbm);
    CHECK(!img::format_of("txt"));
    CHECK(!img::format_of(""));
}

TEST_CASE("orientation helper turns pixels and swaps the full size", "[img][image]") {
    // 2 x 1: left black, right white; turned 90 degrees clockwise: black on top, white below
    img::Image image({0, 0, 0, 255, 255, 255, 255, 255}, 2, 1);
    const auto turned = img::oriented(image, 6);
    CHECK(turned.width == 1);
    CHECK(turned.height == 2);
    CHECK(turned.full_width == 1);
    CHECK(turned.full_height == 2);
    CHECK(turned.pixel(0, 0) == rgb(0, 0, 0));
    CHECK(turned.pixel(0, 1) == rgb(255, 255, 255));
    CHECK(img::oriented(image, 1) == image);
    CHECK(img::oriented(image, 99) == image);
}

TEST_CASE("a JPEG over the allocation limit is decoded reduced, not refused", "[img][decode][qt]") {
    with_qt();
    TempDir dir;
    // 12000 x 12000 grey: 144 Mpx, so 576 MB as RGBA (over MAX_DECODE_BYTES) but only 144 MB to encode here
    QImage image(12000, 12000, QImage::Format_Grayscale8);
    image.fill(Qt::gray);
    const fs::path file = dir.path() / "huge.jpg";
    REQUIRE(image.save(QString::fromStdString(file.string()), "JPEG", 50));
    image = QImage();
    const auto p = img::decode(file, 4096);
    REQUIRE(p.has_value());  // refused before the reduced decode
    CHECK(p->width == 4096);
    CHECK(p->height == 4096);
    // the limit still guards a decode that is not reduced
    CHECK(!img::decode(file, 12000).has_value());
}
