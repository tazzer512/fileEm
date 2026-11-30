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

namespace {

void put_be(Bytes& out, std::uint64_t v, int bytes) {
    for (int i = bytes - 1; i >= 0; --i) {
        out.push_back(static_cast<std::uint8_t>(v >> (8 * i)));
    }
}

Bytes box(const char* type, const Bytes& contents) {
    Bytes out;
    put_be(out, 8 + contents.size(), 4);
    out.insert(out.end(), type, type + 4);
    out.insert(out.end(), contents.begin(), contents.end());
    return out;
}

/// An 8-bit grey w x h codestream of one tile, no smaller resolutions and one empty packet: 82 bytes
/// that decode to mid-grey (128) at any size.
Bytes blank_j2k(std::uint32_t w, std::uint32_t h) {
    Bytes out{0xff, 0x4f, 0xff, 0x51};  // SOC, SIZ
    put_be(out, 41, 2);
    put_be(out, 0, 2);
    for (std::uint32_t v : {w, h, 0u, 0u, w, h, 0u, 0u}) {
        put_be(out, v, 4);
    }
    put_be(out, 1, 2);                                                         // one component
    out.insert(out.end(), {7, 1, 1});                                          // 8 bits, not subsampled
    out.insert(out.end(), {0xff, 0x52, 0, 12, 0, 0, 0, 1, 0, 0, 4, 4, 0, 1});  // COD: no DWT levels
    out.insert(out.end(), {0xff, 0x5c, 0, 4, 0x40, 0x40});                     // QCD
    out.insert(out.end(), {0xff, 0x90, 0, 10, 0, 0});                          // SOT: tile 0
    put_be(out, 15, 4);                                                        // Psot
    out.insert(out.end(), {0, 1, 0xff, 0x93, 0x00, 0xff, 0xd9});               // SOD, an empty packet, EOC
    return out;
}

/// A .jp2 around `codestream` (one 8-bit grey component) with `extra` boxes in its header box.
Bytes jp2_file(const Bytes& codestream, std::uint32_t w, std::uint32_t h, const Bytes& extra) {
    Bytes ihdr;
    put_be(ihdr, h, 4);
    put_be(ihdr, w, 4);
    put_be(ihdr, 1, 2);
    ihdr.insert(ihdr.end(), {7, 7, 0, 0});
    const Bytes colr{1, 0, 0, 0, 0, 0, 17};  // enumerated, greyscale
    Bytes header = concat(box("ihdr", ihdr), box("colr", colr));
    header = concat(header, extra);
    Bytes out{0, 0, 0, 12, 'j', 'P', ' ', ' ', 0x0d, 0x0a, 0x87, 0x0a};
    out = concat(out, box("ftyp", {'j', 'p', '2', ' ', 0, 0, 0, 0, 'j', 'p', '2', ' '}));
    out = concat(out, box("jp2h", header));
    return concat(out, box("jp2c", codestream));
}

/// A palette of `columns` 8-bit columns with one entry (10, 20, 30, ...), and the component mapping
/// that applies it to the one component.
Bytes palette(unsigned columns) {
    Bytes pclr;
    put_be(pclr, 1, 2);
    put_be(pclr, columns, 1);
    pclr.insert(pclr.end(), columns, 7);
    for (unsigned c = 0; c < columns; ++c) {
        pclr.push_back(static_cast<std::uint8_t>(10 * (c + 1)));
    }
    Bytes cmap;
    for (unsigned c = 0; c < columns; ++c) {
        put_be(cmap, 0, 2);
        cmap.push_back(1);
        cmap.push_back(static_cast<std::uint8_t>(c));
    }
    return concat(box("pclr", pclr), box("cmap", cmap));
}

}  // namespace

TEST_CASE("a JPEG 2000 whose only component is marked alpha decodes as grey instead of crashing", "[img][jpeg2000]") {
    // cdef: one channel, number 0, type 1 (opacity), associated with the whole image
    const Bytes cdef = box("cdef", {0, 1, 0, 0, 0, 1, 0, 0});
    CountingSource src(jp2_file(blank_j2k(64, 48), 64, 48, cdef));
    const auto p = jp2::read(src, 100);
    REQUIRE(p.has_value());
    CHECK(p->width == 64);
    CHECK(p->height == 48);
    CHECK(p->pixel(10, 10) == Rgba{128, 128, 128, 255});  // alpha only next to another component (Java)
}

TEST_CASE("a JPEG 2000 palette is budgeted before decoding: a tiny file can't make it allocate gigabytes",
          "[img][jpeg2000]") {
    // control: a small palette image decodes through the palette
    {
        CountingSource src(jp2_file(blank_j2k(64, 48), 64, 48, palette(3)));
        const auto p = jp2::read(src, 100);
        REQUIRE(p.has_value());
        CHECK(p->pixel(5, 5) == rgb(10, 20, 30));
    }
    // 4096 x 4096 is under the pixel cap, and the grey component alone fits the budget...
    {
        CountingSource src(jp2_file(blank_j2k(4096, 4096), 4096, 4096, {}));
        CHECK(jp2::read(src, 4096).has_value());
    }
    // ...but expanded into 8 palette columns next to it, it needs 16M x 9 x 4 bytes (576 MB)
    {
        const Bytes file = jp2_file(blank_j2k(4096, 4096), 4096, 4096, palette(8));
        CHECK(file.size() < 300);
        CountingSource src(file);
        CHECK(!jp2::read(src, 4096).has_value());
    }
    // and 255 columns (16 GB) is refused the same way
    {
        CountingSource src(jp2_file(blank_j2k(4096, 4096), 4096, 4096, palette(255)));
        CHECK(!jp2::read(src, 4096).has_value());
    }
}

TEST_CASE("Netpbm rows a reduced decode skips are seeked past, not read", "[img][netpbm]") {
    // 4000 x 1000 grey (4 MB) read at 10 px: every 400th row is kept
    const std::uint32_t w = 4000, h = 1000;
    Bytes px(static_cast<std::size_t>(w) * h, 0);
    for (std::uint32_t y = 0; y < h; ++y) {
        std::fill_n(px.begin() + static_cast<std::ptrdiff_t>(y * w), w, static_cast<std::uint8_t>(y / 4));
    }
    const Bytes file = netpbm("P5\n4000 1000\n255\n", px);
    CountingSource src(file);
    const auto p = pbm::read(src, 10);
    REQUIRE(p.has_value());
    CHECK(p->full_width == 4000);
    CHECK(src.total < 200'000);  // the header's buffer and three rows, not 4 MB
    // a file cut inside rows that are only skipped is still damaged
    CountingSource cut(Bytes(file.begin(), file.end() - 10));
    CHECK(!pbm::read(cut, 10).has_value());
}
