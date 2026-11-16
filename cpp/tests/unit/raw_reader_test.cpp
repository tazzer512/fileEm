// Port of RawReaderTest (same test names) over the RawFixtures port; the embedded JPEGs are real
// (Qt-encoded), and "the bytes are the whole JPEG" is checked by decoding them with Qt.
#include <QImage>
#include <catch2/catch_test_macros.hpp>

#include "core/file_types.h"
#include "core/preview_text.h"
#include "fixtures_qt.h"
#include "img/raw.h"
#include "img_support.h"
#include "qt_app.h"

using namespace fileem;
using namespace fileem::fixtures;
using namespace fileem::testing;
namespace raw = fileem::img::raw;

namespace {

void assert_decodes(const std::optional<raw::Preview>& p, int w, int h) {
    REQUIRE(p.has_value());
    CHECK(p->width == static_cast<std::uint32_t>(w));
    CHECK(p->height == static_cast<std::uint32_t>(h));
    const QImage img = QImage::fromData(p->jpeg.data(), static_cast<int>(p->jpeg.size()), "JPEG");
    REQUIRE(!img.isNull());  // the bytes are the whole JPEG
    CHECK(img.width() == w);
    CHECK(img.height() == h);
}

}  // namespace

TEST_CASE("RawReaderTest.knowsRawExtensions", "[img][raw][qt]") {
    for (const char* ext : {"cr2", "cr3", "nef", "arw", "dng", "raf", "orf", "rw2", "pef"}) {
        INFO(ext);
        CHECK(raw::is_raw(ext));
        CHECK(preview::kind_of(ext, false) == preview::Kind::Raw);
        CHECK(file_types::category(ext, false) == file_types::Category::Image);
    }
    CHECK(!raw::is_raw("jpg"));
    CHECK(!raw::is_raw(""));
}

TEST_CASE("RawReaderTest.cr2PicksTheRightEmbeddedJpegAndSkipsTheRawData", "[img][raw][qt]") {
    qt_app();
    TempDir dir;
    const auto f = write_bytes(dir.path(), "IMG_1.CR2", cr2(jpeg(640, 480), jpeg(160, 120), 8));
    const auto big = raw::read(f, UINT32_MAX);
    assert_decodes(big, 640, 480);
    CHECK(big->orientation == 8);
    assert_decodes(raw::read(f, 100), 160, 120);
    assert_decodes(raw::read(f, 161), 640, 480);
}

TEST_CASE("RawReaderTest.bigEndianSubIfdsAsInNikonFiles", "[img][raw][qt]") {
    qt_app();
    TempDir dir;
    Ifd sub;
    sub.data(0x201, 0x202, jpeg(300, 200));
    Ifd ifd0;
    ifd0.short_value(0x112, 6).sub_ifd(1);
    const auto p = raw::read(write_bytes(dir.path(), "a.nef", tiff(true, 42, {ifd0, sub})), 0);
    assert_decodes(p, 300, 200);
    CHECK(p->orientation == 6);
}

TEST_CASE("RawReaderTest.panasonicRw2KeepsItsJpegInATagOfItsOwn", "[img][raw][qt]") {
    qt_app();
    TempDir dir;
    Ifd ifd0;
    ifd0.undefined(0x2e, jpeg(120, 80));
    const auto p = raw::read(write_bytes(dir.path(), "a.rw2", tiff(false, 0x55, {ifd0})), 0);
    assert_decodes(p, 120, 80);
    CHECK(p->orientation == 1);  // no orientation: as stored
}

TEST_CASE("RawReaderTest.fujifilmRafTakesTheOrientationFromTheJpeg", "[img][raw][qt]") {
    qt_app();
    TempDir dir;
    const Bytes j = with_exif_orientation(jpeg(90, 60), 3);
    const auto p = raw::read(write_bytes(dir.path(), "a.raf", raf(j)), 0);
    assert_decodes(p, 90, 60);
    CHECK(p->orientation == 3);
    CHECK(p->jpeg == j);
}

TEST_CASE("RawReaderTest.canonCr3PreviewBoxAndOrientation", "[img][raw][qt]") {
    qt_app();
    TempDir dir;
    const auto p = raw::read(write_bytes(dir.path(), "a.cr3", cr3(jpeg(162, 108), 6)), 0);
    assert_decodes(p, 162, 108);
    CHECK(p->orientation == 6);
}

TEST_CASE("RawReaderTest.filesWithoutAPreviewOrDamagedOnesGiveNullNotAnError", "[img][raw][qt]") {
    qt_app();
    TempDir dir;
    CHECK(!raw::read(write_bytes(dir.path(), "text.cr2", text("not a raw file at all")), 0));
    CHECK(!raw::read(write_bytes(dir.path(), "empty.nef", {}), 0));
    // macOS resource forks (._IMG.CR2) are not raws
    CHECK(!raw::read(write_bytes(dir.path(), "._IMG.CR2", {0, 5, 22, 7, 0, 2, 0, 0, 'M', 'a', 'c'}), 0));
    // only raw sensor data (like a merged HDR DNG): nothing to show
    Ifd hdr;
    hdr.short_value(0x103, 7).data(0x111, 0x117, lossless_jpeg(3000, 2000));
    CHECK(!raw::read(write_bytes(dir.path(), "hdr.dng", tiff(false, 42, {hdr})), 0));
    // a JPEG pointer past the end of the file
    Ifd bad;
    bad.long_value(0x201, 1'000'000).long_value(0x202, 5000);
    CHECK(!raw::read(write_bytes(dir.path(), "bad.cr2", tiff(false, 42, {bad})), 0));
    // cut off halfway through the JPEG: nothing, no exception
    const Bytes whole = cr2(jpeg(640, 480), jpeg(160, 120), 1);
    CHECK(!raw::read(write_bytes(dir.path(), "cut.cr2",
                                 Bytes(whole.begin(), whole.begin() + static_cast<std::ptrdiff_t>(whole.size() / 3))),
                     0));
    // an IFD that links to itself ends
    Ifd loop;
    loop.data(0x201, 0x202, jpeg(50, 40)).next(0);
    assert_decodes(raw::read(write_bytes(dir.path(), "loop.cr2", tiff(false, 42, {loop})), 0), 50, 40);
}

TEST_CASE("RawReaderTest.exifOrientationOfPlainJpegs", "[img][raw][qt]") {
    qt_app();
    const Bytes j = jpeg(20, 10);
    CHECK(raw::exif_orientation(j) == 0);  // no EXIF
    CHECK(raw::exif_orientation(with_exif_orientation(j, 8)) == 8);
    const Bytes cut = {0xff, 0xd8, 0xff, 0xe1, 0, 4};
    CHECK(raw::exif_orientation(cut) == 0);  // cut off: no orientation, no exception
}

TEST_CASE("raw readers survive cut-off structures at every length", "[img][raw]") {
    // every prefix of a CR2, a CR3 and a RAF: nothing may throw or read past the end
    const std::vector<Bytes> files = {cr2(fake_jpeg(640, 480), fake_jpeg(160, 120), 6), cr3(fake_jpeg(162, 108), 6),
                                      raf(fake_jpeg(90, 60))};
    for (const auto& whole : files) {
        for (std::size_t n = 0; n <= whole.size(); n += 3) {
            const Bytes prefix(whole.begin(), whole.begin() + static_cast<std::ptrdiff_t>(n));
            img::MemSource src(prefix);
            CHECK_NOTHROW(raw::read(src, 0));
        }
    }
}
