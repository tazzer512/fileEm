// Port of ImageIoReaderTest (same test names): JPEG 2000 through OpenJPEG, Netpbm, the shrink.
#include <catch2/catch_test_macros.hpp>

#include "core/file_types.h"
#include "core/preview_text.h"
#include "img/decode.h"
#include "img/jpeg2000.h"
#include "img/netpbm.h"
#include "img_support.h"

using namespace fileem;
using namespace fileem::fixtures;
using namespace fileem::testing;
namespace jp2 = fileem::img::jpeg2000;
namespace pbm = fileem::img::netpbm;

namespace {

void assert_two_pixels(const std::optional<img::Image>& p, const Rgba& left, const Rgba& right) {
    REQUIRE(p.has_value());
    CHECK(p->width == 2);
    CHECK(p->height == 1);
    CHECK(p->pixel(0, 0) == left);
    CHECK(p->pixel(1, 0) == right);
}

constexpr Rgba RED{255, 0, 0, 255};
constexpr Rgba BLUE{0, 0, 255, 255};
constexpr Rgba BLACK{0, 0, 0, 255};
constexpr Rgba WHITE{255, 255, 255, 255};
constexpr Rgba GREY{200, 200, 200, 255};

}  // namespace

TEST_CASE("ImageIoReaderTest.knowsTheExtensions", "[img][jpeg2000]") {
    for (const char* ext : {"jp2", "j2k", "j2c", "jpc", "jpf", "jpx"}) {
        INFO(ext);
        CHECK(jp2::is_jpeg2000(ext));
        CHECK(preview::kind_of(ext, false) == preview::Kind::ImageIo);
        CHECK(file_types::category(ext, false) == file_types::Category::Image);
        CHECK(img::format_of(ext) == img::Format::Jpeg2000);
    }
    CHECK(img::format_of("J2K") == img::Format::Jpeg2000);
    CHECK(!jp2::is_jpeg2000("jpg"));
    CHECK(!jp2::is_jpeg2000(""));
}

TEST_CASE("ImageIoReaderTest.readsJp2FilesAndBareCodestreams", "[img][jpeg2000]") {
    TempDir dir;
    for (const char* name : {"red-blue.jp2", "red-blue.j2k"}) {
        INFO(name);
        const auto p = jp2::read(jpeg2000_fixture(dir.path(), name), 4096);
        REQUIRE(p.has_value());
        CHECK(p->width == 120);
        CHECK(p->height == 80);
        CHECK(p->pixel(10, 40) == RED);
        CHECK(p->pixel(110, 40) == BLUE);
    }
}

TEST_CASE("ImageIoReaderTest.bigImagesDecodeAStoredSmallerResolutionThenShrinkToTheLimit", "[img][jpeg2000]") {
    TempDir dir;
    const auto f = jpeg2000_fixture(dir.path(), "big.jp2");
    CHECK(jp2::decomposition_levels(f) == 5);  // OpenJPEG's default: 1000, 500, 250 ... px
    CHECK(jp2::decomposition_levels(jpeg2000_fixture(dir.path(), "red-blue.j2k")) == 5);  // bare codestream too
    img::Stats stats;
    const auto p = jp2::read(f, 256, {}, &stats);
    REQUIRE(p.has_value());
    CHECK(stats.jp2_decoded_width == 500);  // the 500 px level, then shrunk to the limit
    CHECK(p->width == 256);
    CHECK(p->height == 154);
    CHECK(p->full_width == 1000);
    CHECK(p->full_height == 600);
    CHECK(p->pixel(5, 77) == RED);
    CHECK(p->pixel(250, 77) == BLUE);

    const auto natural = jp2::read(f, 5000);
    REQUIRE(natural.has_value());
    CHECK(natural->width == 1000);  // never enlarged
    CHECK(jp2::decomposition_levels(write_bytes(dir.path(), "x.jp2", text("text"))) == 0);

    // the smallest stored resolution at least 100 px: 125 (1000 / 2^3)
    img::Stats small;
    const auto s = jp2::read(f, 100, {}, &small);
    REQUIRE(s.has_value());
    CHECK(small.jp2_decoded_width == 125);
    CHECK(std::max(s->width, s->height) == 100);
}

TEST_CASE("ImageIoReaderTest.shrinkingAveragesThePixelsUnderEachTargetPixel", "[img][image]") {
    const std::vector<std::uint8_t> src = {0, 0, 0, 255, 0, 0, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
                                           0, 0, 0, 255, 0, 0, 255, 255, 255, 255, 255, 0,   255, 255, 255, 0};
    const auto out = img::shrink(src.data(), 4, 2, 2, 1);
    CHECK(out[0] == 0);
    CHECK(out[1] == 0);
    CHECK(out[2] == 0x7f);  // black and blue: half blue
    CHECK(out[3] == 0xff);
    CHECK(out[4] == 0xff);
    CHECK(out[7] == 0x7f);  // half transparent white
}

TEST_CASE("ImageIoReaderTest.greyImagesKeepTheirValuesAt8And16Bits", "[img][jpeg2000]") {
    TempDir dir;
    for (const char* name : {"gray.jp2", "gray16.jp2"}) {
        INFO(name);
        const auto p = jp2::read(jpeg2000_fixture(dir.path(), name), 4096);
        REQUIRE(p.has_value());
        CHECK(p->width == 64);
        CHECK(p->pixel(36, 1) == GREY);  // grey 200, opaque, not brightened to 229
    }
}

TEST_CASE("ImageIoReaderTest.netpbmImagesInTheirBinaryTextGreyAndBitmapForms", "[img][netpbm]") {
    TempDir dir;
    for (const char* ext : {"ppm", "PGM", "pbm", "pnm"}) {
        INFO(ext);
        std::string lower = ext;
        for (auto& c : lower)
            c = static_cast<char>(std::tolower(c));
        CHECK(pbm::is_netpbm(lower));
        CHECK(img::format_of(ext) == img::Format::Netpbm);
        CHECK(preview::kind_of(lower, false) == preview::Kind::ImageIo);
        CHECK(file_types::category(lower, false) == file_types::Category::Image);
    }
    CHECK(!pbm::is_netpbm("jp2"));
    const auto d = dir.path();
    // binary PPM (P6): 2x1, red then blue
    assert_two_pixels(pbm::read(write_bytes(d, "a.ppm", netpbm("P6\n2 1\n255\n", {255, 0, 0, 0, 0, 255})), 100), RED,
                      BLUE);
    // text PPM (P3) with a comment
    assert_two_pixels(
        pbm::read(write_bytes(d, "t.ppm", netpbm("P3\n# made by hand\n2 1\n255\n255 0 0  0 0 255\n")), 100), RED, BLUE);
    // grey PGM (P5), 8 and 16 bits: values kept, not brightened
    assert_two_pixels(pbm::read(write_bytes(d, "g.pgm", netpbm("P5\n2 1\n255\n", {200, 0})), 100), GREY, BLACK);
    assert_two_pixels(pbm::read(write_bytes(d, "g16.pgm", netpbm("P5\n2 1\n65535\n", {0xc8, 0xc8, 0, 0})), 100), GREY,
                      BLACK);
    // bitmap PBM (P4): 1 is black
    assert_two_pixels(pbm::read(write_bytes(d, "b.pbm", netpbm("P4\n2 1\n", {0x40})), 100), WHITE, BLACK);
    // 16-bit colour (P6)
    assert_two_pixels(
        pbm::read(
            write_bytes(d, "c16.ppm", netpbm("P6\n2 1\n65535\n", {0xff, 0xff, 0, 0, 0, 0, 0, 0, 0, 0, 0xff, 0xff})),
            100),
        RED, BLUE);
}

TEST_CASE("ImageIoReaderTest.netpbmTextBitmapsAndGreyAndDamagedFiles", "[img][netpbm]") {
    TempDir dir;
    const auto d = dir.path();
    // P1 pixels need no spaces between them; P2 is text grey with a maxval of 15
    assert_two_pixels(pbm::read(write_bytes(d, "t.pbm", text("P1 2 1\n10")), 100), BLACK, WHITE);
    assert_two_pixels(pbm::read(write_bytes(d, "t.pgm", text("P2 2 1 15\n15 0")), 100), WHITE, BLACK);
    // comments inside a P1 file
    assert_two_pixels(pbm::read(write_bytes(d, "c.pbm", text("P1\n# a comment\n2 1\n# another\n1 0\n")), 100), BLACK,
                      WHITE);

    CHECK(!pbm::read(write_bytes(d, "cut.ppm", netpbm("P6\n4 4\n255\n", Bytes(10, 0))), 100));  // cut off
    CHECK(!pbm::read(write_bytes(d, "bad.ppm", text("P9\n1 1\n255\n")), 100));                  // no such type
    CHECK(!pbm::read(write_bytes(d, "zero.pgm", text("P5\n1 1\n0\n ")), 100));                  // maxval 0
    CHECK(!pbm::read(write_bytes(d, "huge.ppm", text("P6\n2000000000 2000000000\n255\n")),
                     100));  // can't allocate gigabytes
    CHECK(!pbm::read(write_bytes(d, "text.pnm", text("hello")), 100));
    CHECK(!pbm::read(write_bytes(d, "empty.pbm", {}), 100));
}

TEST_CASE("ImageIoReaderTest.bigNetpbmImagesAreDecodedSmaller", "[img][netpbm]") {
    TempDir dir;
    const int w = 900, h = 300;
    Bytes px(static_cast<std::size_t>(w) * h * 3, 0);
    for (int i = 0; i < w * h; ++i) {
        px[static_cast<std::size_t>(i) * 3] = i % w < w / 2 ? 255 : 0;
        px[static_cast<std::size_t>(i) * 3 + 2] = i % w < w / 2 ? 0 : 255;
    }
    const auto p = pbm::read(write_bytes(dir.path(), "big.ppm", netpbm("P6\n900 300\n255\n", px)), 128);
    REQUIRE(p.has_value());
    CHECK(p->width == 128);
    CHECK(p->height == 43);
    CHECK(p->full_width == 900);
    CHECK(p->full_height == 300);
    CHECK(p->pixel(3, 20) == RED);
    CHECK(p->pixel(124, 20) == BLUE);
}

TEST_CASE("ImageIoReaderTest.damagedOrOtherFilesGiveNullNotAnError", "[img][jpeg2000]") {
    TempDir dir;
    CHECK(!jp2::read(write_bytes(dir.path(), "text.jp2", text("not an image")), 100));
    CHECK(!jp2::read(write_bytes(dir.path(), "empty.j2k", {}), 100));
    const Bytes whole = read_bytes(jpeg2000_fixture(dir.path(), "big.jp2"));
    CHECK(
        !jp2::read(write_bytes(dir.path(), "cut.jp2", Bytes(whole.begin(), whole.begin() + 60)), 100));  // header only
    // a cut-off codestream: a picture or nothing, never a crash
    const auto half = write_bytes(dir.path(), "half.jp2",
                                  Bytes(whole.begin(), whole.begin() + static_cast<std::ptrdiff_t>(whole.size() / 2)));
    CHECK_NOTHROW(jp2::read(half, 100));
}

TEST_CASE("a JPEG 2000 header promising a huge image without smaller levels gives nothing", "[img][jpeg2000]") {
    // red-blue.j2k's SIZ marker (right after SOC) set to a million pixels square, one tile, and its
    // COD marker to no smaller resolutions: decoding it would need terabytes
    TempDir dir;
    Bytes data = read_bytes(jpeg2000_fixture(dir.path(), "red-blue.j2k"));
    REQUIRE(data[2] == 0xff);
    REQUIRE(data[3] == 0x51);
    const std::uint32_t values[] = {1'000'000, 1'000'000, 0, 0, 1'000'000, 1'000'000};
    for (std::size_t i = 0; i < 6; ++i) {
        for (int k = 0; k < 4; ++k) {
            data[8 + 4 * i + static_cast<std::size_t>(k)] = static_cast<std::uint8_t>(values[i] >> (24 - 8 * k));
        }
    }
    for (std::size_t i = 0; i + 1 < data.size(); ++i) {
        if (data[i] == 0xff && data[i + 1] == 0x52) {
            data[i + 9] = 0;
            break;
        }
    }
    CHECK(!jp2::read(write_bytes(dir.path(), "huge.j2k", data), 96));
}

TEST_CASE("a set stop token interrupts a JPEG 2000 and a Netpbm read", "[img][jpeg2000][netpbm]") {
    TempDir dir;
    std::stop_source stop;
    stop.request_stop();
    CHECK_THROWS_AS(jp2::read(jpeg2000_fixture(dir.path(), "big.jp2"), 64, stop.get_token()), img::Interrupted);
    const auto f = write_bytes(dir.path(), "a.ppm", netpbm("P6\n2 1\n255\n", {255, 0, 0, 0, 0, 255}));
    CHECK_THROWS_AS(pbm::read(f, 100, stop.get_token()), img::Interrupted);
    CHECK(pbm::read(f, 100).has_value());
    CHECK(!img::decode(f, 100, stop.get_token()).has_value());  // decode: stopped means nothing
}
