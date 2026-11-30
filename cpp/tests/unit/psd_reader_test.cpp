// Port of PsdReaderTest (same test names), plus the Rust reader's extra cases.
#include <catch2/catch_test_macros.hpp>

#include "img/psd.h"
#include "img_support.h"

using namespace fileem;
using namespace fileem::fixtures;
using namespace fileem::testing;
namespace psd_ns = fileem::img::psd;

namespace {

img::Image pixels(const std::filesystem::path& file, int max_side, img::Stats* stats = nullptr) {
    auto p = psd_ns::read(file, max_side, {}, stats);
    REQUIRE(p.has_value());
    REQUIRE(p->pixels.has_value());
    return std::move(*p->pixels);
}

Bytes make(Psd d) {
    return psd(d);
}

}  // namespace

TEST_CASE("PsdReaderTest.rawRgbAtFullSize", "[img][psd]") {
    TempDir dir;
    const int w = 4, h = 3;
    Psd d;
    d.width = w;
    d.height = h;
    d.planes = {plane(w, h, [](int x, int) { return x * 60; }), plane(w, h, [](int, int y) { return y * 100; }),
                plane(w, h, [](int, int) { return 7; })};
    const auto p = pixels(write_bytes(dir.path(), "raw.psd", make(d)), 256);
    CHECK(p.width == 4);
    CHECK(p.height == 3);
    CHECK(p.pixel(0, 0) == rgb(0, 0, 7));
    CHECK(p.pixel(3, 2) == rgb(180, 200, 7));
}

TEST_CASE("PsdReaderTest.rleRgbIsScaledDownReadingOnlyTheRowsItNeeds", "[img][psd]") {
    TempDir dir;
    const int w = 200, h = 100;
    Psd d;
    d.width = w;
    d.height = h;
    d.compression = 1;
    d.planes = {plane(w, h, [](int x, int) { return x < 100 ? 255 : 0; }), plane(w, h, [](int, int) { return 0; }),
                plane(w, h, [](int x, int) { return x < 100 ? 0 : 255; })};
    img::Stats stats;
    const auto p = pixels(write_bytes(dir.path(), "rle.psd", make(d)), 50, &stats);
    CHECK(p.width == 50);
    CHECK(p.height == 25);
    CHECK(p.full_width == 200);
    CHECK(p.full_height == 100);
    CHECK(p.pixel(5, 10) == rgb(255, 0, 0));       // left half red
    CHECK(p.pixel(45, 10) == rgb(0, 0, 255));      // right half blue
    CHECK(stats.psd_rows_decompressed == 25 * 3);  // 25 sampled rows of 3 channels, not 100 rows
}

TEST_CASE("PsdReaderTest.aFourthRgbChannelIsTransparency", "[img][psd]") {
    TempDir dir;
    Psd d;
    d.width = 2;
    d.height = 1;
    d.compression = 1;
    d.planes = {plane(2, 1, [](int, int) { return 255; }), plane(2, 1, [](int, int) { return 255; }),
                plane(2, 1, [](int, int) { return 255; }), plane(2, 1, [](int x, int) { return x == 0 ? 0 : 128; })};
    const auto p = pixels(write_bytes(dir.path(), "alpha.psd", make(d)), 10);
    CHECK(p.pixel(0, 0) == Rgba{255, 255, 255, 0});
    CHECK(p.pixel(1, 0) == Rgba{255, 255, 255, 128});
}

TEST_CASE("PsdReaderTest.sixteenBitGrayscaleUsesTheHighByte", "[img][psd]") {
    TempDir dir;
    Psd d;
    d.mode = 1;
    d.depth = 16;
    d.width = 2;
    d.height = 1;
    d.planes = {Bytes{0x12, 0x34, 0xfe, 0xdc}};  // big-endian 0x1234, 0xfedc
    const auto p = pixels(write_bytes(dir.path(), "gray16.psd", make(d)), 10);
    CHECK(p.pixel(0, 0) == rgb(0x12, 0x12, 0x12));
    CHECK(p.pixel(1, 0) == rgb(0xfe, 0xfe, 0xfe));
}

TEST_CASE("PsdReaderTest.cmykIsStoredInvertedAndConvertedToRgb", "[img][psd]") {
    TempDir dir;
    Psd d;
    d.mode = 4;
    d.width = 2;
    d.height = 1;
    d.compression = 1;
    d.planes = {plane(2, 1, [](int, int) { return 255; }), plane(2, 1, [](int, int) { return 255; }),
                plane(2, 1, [](int, int) { return 255; }), plane(2, 1, [](int x, int) { return x == 0 ? 255 : 0; })};
    const auto p = pixels(write_bytes(dir.path(), "cmyk.psd", make(d)), 10);
    CHECK(p.pixel(0, 0) == rgb(255, 255, 255));  // no ink: white
    CHECK(p.pixel(1, 0) == rgb(0, 0, 0));        // full black ink
}

TEST_CASE("PsdReaderTest.indexedColorsComeFromThePalette", "[img][psd]") {
    TempDir dir;
    Bytes palette(768, 0);
    palette[3] = 10;
    palette[256 + 3] = 20;
    palette[512 + 3] = 30;
    Psd d;
    d.mode = 2;
    d.planes = {Bytes{3}};
    d.color_data = palette;
    CHECK(pixels(write_bytes(dir.path(), "indexed.psd", make(d)), 10).pixel(0, 0) == rgb(10, 20, 30));
}

TEST_CASE("PsdReaderTest.bigDocumentsInPsbFormatAreReadToo", "[img][psd]") {
    TempDir dir;
    Psd d;
    d.version = 2;
    d.width = 3;
    d.height = 2;
    d.compression = 1;
    d.planes = {plane(3, 2, [](int, int) { return 1; }), plane(3, 2, [](int, int) { return 2; }),
                plane(3, 2, [](int, int) { return 3; })};
    CHECK(pixels(write_bytes(dir.path(), "big.psb", make(d)), 10).pixel(2, 1) == rgb(1, 2, 3));
}

TEST_CASE("PsdReaderTest.withoutAUsableCompositeTheEmbeddedJpegIsUsed", "[img][psd]") {
    TempDir dir;
    const Bytes thumb = psd_jpeg_thumbnail(fake_jpeg(16, 8));
    Psd zip;
    zip.width = 2;
    zip.height = 2;
    zip.compression = 2;
    zip.resources = thumb;
    zip.planes = {Bytes(4, 0), Bytes(4, 0), Bytes(4, 0)};
    const auto p = psd_ns::read(write_bytes(dir.path(), "zip.psd", make(zip)), 64);
    REQUIRE(p.has_value());
    CHECK(!p->pixels.has_value());
    REQUIRE(p->jpeg.size() > 2);
    CHECK(p->jpeg[0] == 0xff);
    CHECK(p->jpeg[1] == 0xd8);

    // a blank composite (saved without "maximize compatibility") also prefers the thumbnail
    Psd blank;
    blank.width = 2;
    blank.height = 2;
    blank.resources = thumb;
    blank.planes = {plane(2, 2, [](int, int) { return 255; }), plane(2, 2, [](int, int) { return 255; }),
                    plane(2, 2, [](int, int) { return 255; })};
    CHECK(!psd_ns::read(write_bytes(dir.path(), "blank.psd", make(blank)), 64)->jpeg.empty());
    // ... but a genuinely plain image without a thumbnail is still shown
    Psd plain;
    plain.width = 2;
    plain.height = 2;
    plain.planes = {plane(2, 2, [](int, int) { return 9; }), plane(2, 2, [](int, int) { return 9; }),
                    plane(2, 2, [](int, int) { return 9; })};
    CHECK(pixels(write_bytes(dir.path(), "plain.psd", make(plain)), 64).pixel(0, 0) == rgb(9, 9, 9));
}

TEST_CASE("PsdReaderTest.damagedOrUnsupportedFilesGiveNoPreviewInsteadOfGarbage", "[img][psd]") {
    TempDir dir;
    const int w = 10, h = 10;
    Psd good;
    good.width = w;
    good.height = h;
    good.compression = 1;
    good.planes = {plane(w, h, [](int x, int) { return x; }), plane(w, h, [](int, int y) { return y; }),
                   plane(w, h, [](int, int) { return 1; })};
    const Bytes all = make(good);
    const auto cut = write_bytes(dir.path(), "truncated.psd", Bytes(all.begin(), all.end() - 40));
    CHECK(!psd_ns::read(cut, 10).has_value());  // truncated image data

    Psd lab;
    lab.mode = 9;
    lab.depth = 8;
    lab.planes = {Bytes{1}, Bytes{2}, Bytes{3}};
    CHECK(!psd_ns::read(write_bytes(dir.path(), "lab.psd", make(lab)), 10).has_value());  // Lab without a thumbnail

    CHECK_THROWS_AS(psd_ns::read(write_bytes(dir.path(), "fake.psd", text("not a psd")), 10), img::Error);
    Psd ones;
    ones.planes = {Bytes{1}, Bytes{1}, Bytes{1}};
    Bytes huge = make(ones);
    huge[14] = 0x7f;  // height 2 billion
    CHECK_THROWS_AS(psd_ns::read(write_bytes(dir.path(), "huge2.psd", huge), 10), img::Error);
}

TEST_CASE("PsdReaderTest.psdAndPsbAreRecognised", "[img][psd]") {
    CHECK(psd_ns::is_psd("psd"));
    CHECK(psd_ns::is_psd("psb"));
    CHECK(!psd_ns::is_psd("png"));
    CHECK(!psd_ns::is_psd(""));
}

TEST_CASE("a set stop token interrupts reading the composite", "[img][psd]") {
    TempDir dir;
    Psd d;
    d.planes = {Bytes{255}, Bytes{0}, Bytes{0}};
    const auto f = write_bytes(dir.path(), "red.psd", make(d));
    std::stop_source stop;
    stop.request_stop();
    CHECK_THROWS_AS(psd_ns::read(f, 10, stop.get_token()), img::Interrupted);
    CHECK(psd_ns::read(f, 10).has_value());
}

TEST_CASE("a Photoshop file claiming more than the allowed size gives nothing without allocating it", "[img][psd]") {
    TempDir dir;
    // a PSB claiming 300000 x 300000 px with three RLE channels: its row table alone would be 3.6 MB
    // times 56 channels; the reader checks every length against the file before it allocates
    Psd d;
    d.version = 2;
    d.width = 300000;
    d.height = 300000;
    d.compression = 1;
    d.planes = {Bytes{1}, Bytes{1}, Bytes{1}};
    Bytes b = make(d);
    const auto f = write_bytes(dir.path(), "claim.psb", b);
    auto p = psd_ns::read(f, 100);
    CHECK(!p.has_value());
    // a PSD with such sides is refused by the header check
    d.version = 1;
    CHECK_THROWS_AS(psd_ns::read(write_bytes(dir.path(), "claim.psd", make(d)), 100), img::Error);
}

TEST_CASE("a PSB RLE row longer than PackBits can make is damage, not a buffer to allocate", "[img][psd]") {
    // one 16 px grey row whose table entry claims 64 MB; the source holds those bytes (as zeros), so
    // only the PackBits limit (16 + 16 / 128 + 2 bytes) can stop the reader
    Psd d;
    d.version = 2;
    d.mode = 1;
    d.width = 16;
    d.planes = {plane(16, 1, [](int, int) { return 9; })};
    d.compression = 1;
    Bytes b = make(d);
    const std::size_t row = pack_bits(d.planes[0]).size();
    const std::size_t entry = b.size() - row - 4;
    const std::uint32_t claimed = 64u << 20;
    for (int k = 0; k < 4; ++k) {
        b[entry + static_cast<std::size_t>(k)] = static_cast<std::uint8_t>(claimed >> (24 - 8 * k));
    }
    {
        CountingSource src(b, b.size() + claimed);
        CHECK(!psd_ns::read(src, 100).has_value());  // no thumbnail to fall back to
        CHECK(src.largest < 4096);
    }
    // control: the honest length decodes
    CountingSource honest(make(d));
    const auto p = psd_ns::read(honest, 100);
    REQUIRE(p.has_value());
    REQUIRE(p->pixels.has_value());
    CHECK(p->pixels->pixel(3, 0) == rgb(9, 9, 9));
}

TEST_CASE("a tall RLE document keeps only its sampled rows of the length table", "[img][psd]") {
    // 1 x 100000 px PSB: its table has 100000 four-byte entries; 10 rows are sampled
    Psd d;
    d.version = 2;
    d.mode = 1;
    d.width = 1;
    d.height = 100000;
    d.compression = 1;
    d.planes = {plane(1, 100000, [](int, int y) { return y / 1000; })};
    CountingSource src(make(d));
    img::Stats stats;
    const auto p = psd_ns::read(src, 10, {}, &stats);
    REQUIRE(p.has_value());
    REQUIRE(p->pixels.has_value());
    CHECK(p->pixels->height == 10);
    CHECK(p->pixels->pixel(0, 0) == rgb(5, 5, 5));     // row 5000
    CHECK(p->pixels->pixel(0, 9) == rgb(95, 95, 95));  // row 95000
    CHECK(stats.psd_rows_decompressed == 10);
    CHECK(src.largest <= 16384 * 4);  // the table is read in pieces, never whole (400 KB)
}
