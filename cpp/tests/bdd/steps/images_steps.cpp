// Steps of spec/features/images/image_readers.feature (PsdReaderTest, RawReaderTest,
// ImageIoReaderTest). Files are built by tests/fixtures into <tmp>; the Qt decoder (QImageReader)
// is installed on first use; nothing here touches anything outside <tmp>.
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

#include "core/fs_util.h"
#include "core/text.h"
#include "fixtures_qt.h"
#include "img/decode.h"
#include "img/jpeg2000.h"
#include "img/netpbm.h"
#include "img/psd.h"
#include "img/qt_decoder.h"
#include "img/raw.h"
#include "steps.h"
#include "world.h"

namespace {

namespace fs = std::filesystem;
using namespace fileem;
using fileem::bdd::StepArgs;
using fileem::bdd::World;
using fixtures::Bytes;
using Rgba = std::array<std::uint8_t, 4>;

void expect(bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

std::vector<std::string> split_list(const std::string& s) {
    std::vector<std::string> out;
    std::stringstream in(s);
    std::string part;
    while (std::getline(in, part, ',')) {
        const auto a = part.find_first_not_of(' ');
        out.push_back(a == std::string::npos ? "" : part.substr(a, part.find_last_not_of(' ') - a + 1));
    }
    return out;
}

/// Per-scenario state: the file just built, what decoding it gave, and the decoder to put back.
struct ImgState {
    fs::path file;
    fs::path second;
    std::optional<img::Image> image;
    img::Stats stats;
    std::vector<Rgba> expected;
    int expected_w = 0;
    std::shared_ptr<img::CommonDecoder> saved;
    bool swapped = false;

    ~ImgState() {
        if (swapped) {
            img::set_common_decoder(saved);
        }
    }
};

ImgState& st(World& w) {
    static bool installed = false;
    if (!installed) {
        img::install_qt_decoder();
        installed = true;
    }
    return w.state<ImgState>();
}

fs::path write(World& w, const std::string& name, const Bytes& data) {
    const fs::path p = w.path(name);
    fs::create_directories(p.parent_path());
    std::ofstream out(p, std::ios::binary);
    out.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
    return p;
}

img::Image decode_file(const fs::path& p, int limit, img::Stats* stats = nullptr) {
    auto image = img::decode(p, limit, {}, stats);
    expect(image.has_value(), "nothing was decoded from " + p.filename().string());
    return std::move(*image);
}

void expect_pixel(const img::Image& i, int x, int y, const Rgba& want) {
    const Rgba got = i.pixel(x, y);
    expect(got == want, "pixel " + std::to_string(x) + "," + std::to_string(y) + " is " + std::to_string(got[0]) + "," +
                            std::to_string(got[1]) + "," + std::to_string(got[2]) + "," + std::to_string(got[3]) +
                            ", wanted " + std::to_string(want[0]) + "," + std::to_string(want[1]) + "," +
                            std::to_string(want[2]) + "," + std::to_string(want[3]));
}

fixtures::Psd rgb_psd(int w, int h, const std::function<int(int, int)>& r, const std::function<int(int, int)>& g,
                      const std::function<int(int, int)>& b) {
    fixtures::Psd d;
    d.width = static_cast<std::uint32_t>(w);
    d.height = static_cast<std::uint32_t>(h);
    d.planes = {fixtures::plane(d.width, d.height, r), fixtures::plane(d.width, d.height, g),
                fixtures::plane(d.width, d.height, b)};
    return d;
}

using fileem::bdd::Step;

// ---- Photoshop ----

const Step psd_raw("a {int}×{int} raw RGB Photoshop file with known pixels", [](World& w, const StepArgs& a) {
    auto& s = st(w);
    const int pw = static_cast<int>(a.integer(0));
    const int ph = static_cast<int>(a.integer(1));
    const auto d = rgb_psd(
        pw, ph, [](int x, int) { return x * 60; }, [](int, int y) { return y * 100; }, [](int, int) { return 7; });
    s.file = write(w, "raw.psd", fixtures::psd(d));
    s.expected.clear();
    for (int y = 0; y < ph; ++y) {
        for (int x = 0; x < pw; ++x) {
            s.expected.push_back({static_cast<std::uint8_t>(x * 60), static_cast<std::uint8_t>(y * 100), 7, 255});
        }
    }
    s.expected_w = pw;
});

const Step psd_rle("a {int}×{int} RLE-compressed RGB Photoshop file", [](World& w, const StepArgs& a) {
    auto& s = st(w);
    const int pw = static_cast<int>(a.integer(0));
    auto d = rgb_psd(
        pw, static_cast<int>(a.integer(1)), [pw](int x, int) { return x < pw / 2 ? 255 : 0; },
        [](int, int) { return 0; }, [pw](int x, int) { return x < pw / 2 ? 0 : 255; });
    d.compression = 1;
    s.file = write(w, "rle.psd", fixtures::psd(d));
});

const Step decode_limit("I decode it with a limit of {int} px", [](World& w, const StepArgs& a) {
    auto& s = st(w);
    s.stats = {};
    s.image = img::decode(s.file, static_cast<int>(a.integer(0)), {}, &s.stats);
});

const Step image_exact("the image is {int}×{int} with exactly those pixels", [](World& w, const StepArgs& a) {
    auto& s = st(w);
    expect(s.image.has_value(), "nothing decoded");
    expect(s.image->width == a.integer(0) && s.image->height == a.integer(1), "wrong size");
    for (int y = 0; y < s.image->height; ++y) {
        for (int x = 0; x < s.image->width; ++x) {
            expect_pixel(*s.image, x, y, s.expected.at(static_cast<std::size_t>(y * s.expected_w + x)));
        }
    }
});

const Step image_colours("the image is {int}×{int} with the right colours", [](World& w, const StepArgs& a) {
    auto& s = st(w);
    expect(s.image.has_value(), "nothing decoded");
    expect(s.image->width == a.integer(0) && s.image->height == a.integer(1),
           "wrong size " + std::to_string(s.image->width) + "×" + std::to_string(s.image->height));
    expect_pixel(*s.image, 10, 10, {255, 0, 0, 255});
    expect_pixel(*s.image, s.image->width - 10, 10, {0, 0, 255, 255});
});

const Step only_sampled("only the sampled rows were decompressed", [](World& w, const StepArgs&) {
    auto& s = st(w);
    // 75 output rows of 3 channels, not the 300 rows of the file
    expect(s.image.has_value() && s.stats.psd_rows_decompressed == static_cast<std::size_t>(s.image->height) * 3,
           "decompressed " + std::to_string(s.stats.psd_rows_decompressed) + " rows");
});

const Step psd_alpha("a 2×1 RGBA Photoshop file with a half-transparent pixel", [](World& w, const StepArgs&) {
    auto& s = st(w);
    fixtures::Psd d;
    d.width = 2;
    d.height = 1;
    d.compression = 1;
    const auto all = [](int, int) { return 255; };
    d.planes = {fixtures::plane(2, 1, all), fixtures::plane(2, 1, all), fixtures::plane(2, 1, all),
                fixtures::plane(2, 1, [](int x, int) { return x == 0 ? 0 : 128; })};
    s.file = write(w, "alpha.psd", fixtures::psd(d));
});

const Step psd_alpha_then("the decoded pixel keeps that alpha", [](World& w, const StepArgs&) {
    const auto i = decode_file(st(w).file, 10);
    expect_pixel(i, 0, 0, {255, 255, 255, 0});
    expect_pixel(i, 1, 0, {255, 255, 255, 128});
});

const Step psd_grey16("a 16-bit greyscale Photoshop file with value 0x8040", [](World& w, const StepArgs&) {
    fixtures::Psd d;
    d.mode = 1;
    d.depth = 16;
    d.planes = {Bytes{0x80, 0x40}};
    st(w).file = write(w, "gray16.psd", fixtures::psd(d));
});

const Step psd_grey16_then("the decoded pixel is grey 0x80", [](World& w, const StepArgs&) {
    expect_pixel(decode_file(st(w).file, 10), 0, 0, {0x80, 0x80, 0x80, 255});
});

const Step psd_cmyk("a CMYK Photoshop file with a pure cyan pixel", [](World& w, const StepArgs&) {
    fixtures::Psd d;
    d.mode = 4;
    // stored inverted: 0 is full ink, 255 none
    d.planes = {Bytes{0}, Bytes{255}, Bytes{255}, Bytes{255}};
    st(w).file = write(w, "cmyk.psd", fixtures::psd(d));
});

const Step psd_cmyk_then("the decoded pixel is cyan in RGB", [](World& w, const StepArgs&) {
    expect_pixel(decode_file(st(w).file, 10), 0, 0, {0, 255, 255, 255});
});

const Step psd_indexed("an indexed Photoshop file whose palette maps 1 to green", [](World& w, const StepArgs&) {
    Bytes palette(768, 0);
    palette[256 + 1] = 255;  // index 1: green
    fixtures::Psd d;
    d.mode = 2;
    d.color_data = palette;
    d.planes = {Bytes{1}};
    st(w).file = write(w, "indexed.psd", fixtures::psd(d));
});

const Step psd_indexed_then("the decoded pixel with index 1 is green", [](World& w, const StepArgs&) {
    expect_pixel(decode_file(st(w).file, 10), 0, 0, {0, 255, 0, 255});
});

const Step psb("a PSB file with RLE data", [](World& w, const StepArgs&) {
    auto& s = st(w);
    auto d = rgb_psd(
        3, 2, [](int x, int) { return x * 10 + 1; }, [](int, int y) { return y * 30 + 2; }, [](int, int) { return 3; });
    d.compression = 1;
    s.file = write(w, "big.psb", fixtures::psd(d));
    d.version = 1;
    s.second = write(w, "same.psd", fixtures::psd(d));
});

const Step psb_then("it decodes like the same PSD", [](World& w, const StepArgs&) {
    auto& s = st(w);
    const auto a = decode_file(s.file, 10);
    const auto b = decode_file(s.second, 10);
    expect(a == b && a.width == 3 && a.height == 2, "the PSB and the PSD differ");
    expect_pixel(a, 2, 1, {21, 32, 3, 255});
});

const Step psd_thumb("a Photoshop file in an unsupported mode with an embedded JPEG thumbnail",
                     [](World& w, const StepArgs&) {
                         fixtures::Psd d;
                         d.mode = 9;  // Lab: no composite this reader can use
                         d.width = 2;
                         d.height = 2;
                         d.planes = {Bytes(4, 1), Bytes(4, 2), Bytes(4, 3)};
                         d.resources = fixtures::psd_jpeg_thumbnail(fixtures::jpeg(16, 8));
                         st(w).file = write(w, "lab.psd", fixtures::psd(d));
                     });

const Step psd_thumb_then("the embedded JPEG is decoded", [](World& w, const StepArgs&) {
    const auto i = decode_file(st(w).file, 64);
    expect(i.width == 16 && i.height == 8, "the thumbnail is 16×8");
    expect(i.pixel(2, 4)[0] > 200 && i.pixel(13, 4)[0] < 60, "left half red, right black");
});

const Step psd_damaged_truncated("a truncated Photoshop file decodes to nothing", [](World& w, const StepArgs&) {
    auto d = rgb_psd(10, 10, [](int x, int) { return x; }, [](int, int y) { return y; }, [](int, int) { return 1; });
    d.compression = 1;
    Bytes all = fixtures::psd(d);
    all.resize(all.size() - 40);
    expect(!img::decode(write(w, "truncated.psd", all), 10).has_value(), "a picture came out");
});

const Step psd_damaged_claim("a Photoshop file claiming {int}×{int} px decodes to nothing without allocating it",
                             [](World& w, const StepArgs& a) {
                                 fixtures::Psd d;
                                 d.width = static_cast<std::uint32_t>(a.integer(0));
                                 d.height = static_cast<std::uint32_t>(a.integer(1));
                                 d.compression = 1;
                                 d.planes = {Bytes{1}, Bytes{1}, Bytes{1}};
                                 expect(!img::decode(write(w, "claim.psd", fixtures::psd(d)), 100).has_value(),
                                        "PSD: a picture came out");
                                 d.version = 2;
                                 expect(!img::decode(write(w, "claim.psb", fixtures::psd(d)), 100).has_value(),
                                        "PSB: a picture came out");
                             });

const Step psd_wrong_signature("a file with a wrong signature decodes to nothing", [](World& w, const StepArgs&) {
    Bytes b = fixtures::psd(fixtures::Psd{});
    b[0] = 'X';
    expect(!img::decode(write(w, "wrong.psd", b), 10).has_value(), "a picture came out");
    expect(!img::decode(write(w, "text.psd", fixtures::text("not a psd")), 10).has_value(), "a picture came out");
});

const Step psd_extensions("{string} and {string} are Photoshop files and {string} is not", [](World&,
                                                                                              const StepArgs& a) {
    const auto ext = [](const std::string& name) {
        const auto lower = fileem::text::to_lower(name);
        return lower.substr(lower.rfind('.') + 1);
    };
    expect(img::psd::is_psd(ext(a.str(0))) && img::psd::is_psd(ext(a.str(1))), "not recognised");
    expect(!img::psd::is_psd(ext(a.str(2))), "png recognised");
});

// ---- camera raw ----

const Step raw_extensions("{string} are camera raw extensions", [](World&, const StepArgs& a) {
    for (const auto& e : split_list(a.str(0))) {
        expect(img::raw::is_raw(e), e + " is not a raw extension");
    }
});
const Step raw_not("{string} is not", [](World&, const StepArgs& a) {
    expect(!img::raw::is_raw(a.str(0)), a.str(0) + " is a raw extension");
});

const Step cr2_step(
    "a CR2 file with a 160×120 JPEG, a 1600×1200 JPEG and lossless sensor data that also starts with FFD8",
    [](World& w, const StepArgs&) {
        st(w).file = write(w, "IMG_1.CR2", fixtures::cr2(fixtures::jpeg(1600, 1200), fixtures::jpeg(160, 120), 1));
    });

std::optional<img::raw::Preview> raw_of(World& w, std::uint32_t min_side) {
    return img::raw::read(st(w).file, min_side);
}

const Step cr2_thumb("a thumbnail of {int} px uses the 160×120 JPEG", [](World& w, const StepArgs& a) {
    const auto p = raw_of(w, static_cast<std::uint32_t>(a.integer(0)));
    expect(p && p->width == 160 && p->height == 120, "not the 160×120 JPEG");
});
const Step cr2_preview("the preview uses the 1600×1200 JPEG", [](World& w, const StepArgs&) {
    const auto p = raw_of(w, UINT32_MAX);
    expect(p && p->width == 1600 && p->height == 1200, "not the 1600×1200 JPEG");
});
const Step cr2_never("the sensor data is never chosen", [](World& w, const StepArgs&) {
    for (const std::uint32_t side : {0u, 100u, 161u, 1600u, 2000u, 5000u, UINT32_MAX}) {
        const auto p = raw_of(w, side);
        expect(p && p->width != 4000 && p->height != 3000 && p->jpeg.size() > 64,
               "the lossless data was chosen for " + std::to_string(side));
    }
});

const Step nef_step("a big-endian NEF with its preview JPEG in a sub-IFD", [](World& w, const StepArgs&) {
    fixtures::Ifd sub;
    sub.data(0x201, 0x202, fixtures::jpeg(300, 200));
    fixtures::Ifd ifd0;
    ifd0.short_value(0x112, 6).sub_ifd(1);
    st(w).file = write(w, "a.nef", fixtures::tiff(true, 42, {ifd0, sub}));
});
const Step nef_then("the preview JPEG is found", [](World& w, const StepArgs&) {
    const auto p = raw_of(w, 0);
    expect(p && p->width == 300 && p->height == 200 && p->orientation == 6, "the sub-IFD JPEG was not found");
});

const Step rw2_step("an RW2 file with a JPEG in tag 0x2E", [](World& w, const StepArgs&) {
    fixtures::Ifd ifd0;
    ifd0.undefined(0x2e, fixtures::jpeg(120, 80));
    st(w).file = write(w, "a.rw2", fixtures::tiff(false, 0x55, {ifd0}));
});
const Step rw2_then("the JPEG is found", [](World& w, const StepArgs&) {
    const auto p = raw_of(w, 0);
    expect(p && p->width == 120 && p->height == 80 && p->orientation == 1, "the JpgFromRaw JPEG was not found");
});

const Step raf_step("a RAF file whose embedded JPEG has orientation {int}", [](World& w, const StepArgs& a) {
    st(w).file = write(w, "a.raf",
                       fixtures::raf(fixtures::with_exif_orientation(fixtures::jpeg(90, 60),
                                                                     static_cast<std::uint16_t>(a.integer(0)))));
});
const Step raf_then("the decoded image is turned 90° clockwise", [](World& w, const StepArgs&) {
    const auto i = decode_file(st(w).file, 200);
    expect(i.width == 60 && i.height == 90, "not turned");
    expect(i.pixel(30, 5)[0] > 200 && i.pixel(30, 85)[0] < 50, "the red half is not on top");
});

const Step cr3_step("a CR3 file with a PRVW preview and orientation {int} in CMT1", [](World& w, const StepArgs& a) {
    st(w).file = write(w, "a.cr3", fixtures::cr3(fixtures::jpeg(162, 108), static_cast<std::uint16_t>(a.integer(0))));
});
const Step cr3_then("the decoded image is the PRVW JPEG turned 90° counter-clockwise", [](World& w, const StepArgs&) {
    const auto i = decode_file(st(w).file, 200);
    expect(i.width == 108 && i.height == 162, "not turned");
    expect(i.pixel(54, 155)[0] > 200 && i.pixel(54, 5)[0] < 50, "the red half is not at the bottom");
});

const Step raw_dng("a DNG without an embedded JPEG decodes to nothing", [](World& w, const StepArgs&) {
    fixtures::Ifd hdr;
    hdr.short_value(0x103, 7).data(0x111, 0x117, fixtures::lossless_jpeg(3000, 2000));
    expect(!img::decode(write(w, "hdr.dng", fixtures::tiff(false, 42, {hdr})), 100).has_value(), "a picture came out");
});
const Step raw_truncated("a truncated CR2 decodes to nothing", [](World& w, const StepArgs&) {
    Bytes whole = fixtures::cr2(fixtures::jpeg(640, 480), fixtures::jpeg(160, 120), 1);
    whole.resize(whole.size() / 3);
    expect(!img::decode(write(w, "cut.cr2", whole), 100).has_value(), "a picture came out");
});
const Step raw_loop("an IFD loop decodes to nothing without hanging", [](World& w, const StepArgs&) {
    fixtures::Ifd loop;
    loop.short_value(0x103, 6).next(0);  // links to itself, holds no JPEG
    expect(!img::decode(write(w, "loop.cr2", fixtures::tiff(false, 42, {loop})), 100).has_value(),
           "a picture came out");
    fixtures::Ifd a;
    fixtures::Ifd b;
    a.next(1).sub_ifd(1);
    b.next(0).sub_ifd(0);
    expect(!img::decode(write(w, "loop2.cr2", fixtures::tiff(true, 42, {a, b})), 100).has_value(),
           "a picture came out");
});

const Step jpeg_orientation("a JPEG with EXIF orientation {int}", [](World& w, const StepArgs& a) {
    auto& s = st(w);
    s.file = write(w, "o.jpg",
                   fixtures::with_exif_orientation(fixtures::jpeg(20, 10), static_cast<std::uint16_t>(a.integer(0))));
});
const Step jpeg_orientation_then("its orientation is read as {int}", [](World& w, const StepArgs& a) {
    std::ifstream in(st(w).file, std::ios::binary);
    const Bytes data((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    const int got = img::raw::exif_orientation(data);
    expect(got == a.integer(0), "orientation " + std::to_string(got));
});

const Step jpeg_thumb("a {int}×{int} JPEG with orientation {int}", [](World& w, const StepArgs& a) {
    st(w).file = write(
        w, "p.jpg",
        fixtures::with_exif_orientation(fixtures::jpeg(static_cast<int>(a.integer(0)), static_cast<int>(a.integer(1))),
                                        static_cast<std::uint16_t>(a.integer(2))));
});
const Step jpeg_thumb_then("its thumbnail is {int}×{int}", [](World& w, const StepArgs& a) {
    const auto i = decode_file(st(w).file, 96);
    expect(i.width == a.integer(0) && i.height == a.integer(1),
           "thumbnail is " + std::to_string(i.width) + "×" + std::to_string(i.height));
});

// ---- JPEG 2000 and Netpbm ----

const Step jp2_extensions("{string} are JPEG 2000 extensions", [](World&, const StepArgs& a) {
    for (const auto& e : split_list(a.str(0))) {
        expect(img::jpeg2000::is_jpeg2000(e), e + " is not JPEG 2000");
    }
});
const Step pbm_extensions("{string} are Netpbm extensions", [](World&, const StepArgs& a) {
    for (const auto& e : split_list(a.str(0))) {
        expect(img::netpbm::is_netpbm(e), e + " is not Netpbm");
    }
});

fs::path copy_fixture(World& w, const std::string& name) {
    const fs::path to = w.path(name);
    fs::create_directories(to.parent_path());
    fs::copy_file(fs::path(FILEEM_TEST_DATA) / "jpeg2000" / name, to, fs::copy_options::overwrite_existing);
    return to;
}

const Step two_fixtures("the OpenJPEG test files {string} and {string}", [](World& w, const StepArgs& a) {
    auto& s = st(w);
    s.file = copy_fixture(w, a.str(0));
    s.second = copy_fixture(w, a.str(1));
});
const Step one_fixture("the OpenJPEG test file {string}",
                       [](World& w, const StepArgs& a) { st(w).file = copy_fixture(w, a.str(0)); });

const Step jp2_both("both decode to 120×80 images, red on the left and blue on the right",
                    [](World& w, const StepArgs&) {
                        auto& s = st(w);
                        for (const auto& f : {s.file, s.second}) {
                            const auto i = decode_file(f, 4096);
                            expect(i.width == 120 && i.height == 80, f.filename().string() + " is not 120×80");
                            expect_pixel(i, 10, 40, {255, 0, 0, 255});
                            expect_pixel(i, 110, 40, {0, 0, 255, 255});
                        }
                    });

const Step jp2_level("the smallest stored resolution at least {int} px was decoded", [](World& w, const StepArgs& a) {
    auto& s = st(w);
    expect(s.image.has_value(), "nothing decoded");
    // big.jp2 is 1000 px wide with 5 levels: 1000, 500, 250, 125, 62; the smallest one >= 100 is 125
    const int limit = static_cast<int>(a.integer(0));
    int want = 1000;
    for (int level = 0; level < s.stats.jp2_levels && (want + 1) / 2 >= limit; ++level) {
        want = (want + 1) / 2;
    }
    expect(s.stats.jp2_decoded_width == want,
           "decoded the " + std::to_string(s.stats.jp2_decoded_width) + " px level, wanted " + std::to_string(want));
});
const Step longest_side("the image's longest side is {int} px", [](World& w, const StepArgs& a) {
    const auto& i = st(w).image;
    expect(i.has_value() && std::max(i->width, i->height) == a.integer(0), "wrong longest side");
});

const Step shrink_given("a 2×1 image of black and white", [](World& w, const StepArgs&) {
    auto& s = st(w);
    s.image = img::Image({0, 0, 0, 255, 255, 255, 255, 255}, 2, 1);
});
const Step shrink_when("it is shrunk to 1×1", [](World& w, const StepArgs&) {
    auto& s = st(w);
    s.image = img::Image(img::shrink(s.image->rgba.data(), 2, 1, 1, 1), 1, 1);
});
const Step shrink_then("the pixel is mid grey",
                       [](World& w, const StepArgs&) { expect_pixel(*st(w).image, 0, 0, {127, 127, 127, 255}); });

const Step grey_then("their decoded grey values equal the stored ones (16-bit: the high byte), not brightened",
                     [](World& w, const StepArgs&) {
                         auto& s = st(w);
                         for (const auto& f : {s.file, s.second}) {
                             const auto i = decode_file(f, 4096);
                             expect(i.width == 64, f.filename().string() + " is not 64 wide");
                             expect_pixel(i, 36, 1, {200, 200, 200, 255});  // not 229
                         }
                     });

// "<form> Netpbm file with known pixels": 3×2, the same six colours in every form
const std::vector<Rgba> kPixels = {{255, 0, 0, 255},  {0, 255, 0, 255},    {0, 0, 255, 255},
                                   {10, 20, 30, 255}, {200, 100, 50, 255}, {255, 255, 255, 255}};

const Step pbm_given("a {} Netpbm file with known pixels", [](World& w, const StepArgs& a) {
    auto& s = st(w);
    const std::string& form = a.str(0);
    Bytes data;
    s.expected.clear();
    s.expected_w = 3;
    std::string name = "known.ppm";
    if (form == "P6 binary colour") {
        data = fixtures::text("P6\n3 2\n255\n");
        for (const auto& p : kPixels) {
            data.insert(data.end(), p.begin(), p.begin() + 3);
        }
        s.expected = kPixels;
    } else if (form == "P3 text colour") {
        std::string t = "P3\n# six pixels\n3 2\n255\n";
        for (const auto& p : kPixels) {
            t += std::to_string(p[0]) + " " + std::to_string(p[1]) + " " + std::to_string(p[2]) + "\n";
        }
        data = fixtures::text(t);
        s.expected = kPixels;
    } else if (form == "P5 binary grey") {
        data = fixtures::text("P5\n3 2\n255\n");
        for (const std::uint8_t v : std::initializer_list<std::uint8_t>{0, 50, 100, 150, 200, 255}) {
            data.push_back(v);
            s.expected.push_back({v, v, v, 255});
        }
        name = "known.pgm";
    } else if (form == "P4 binary bitmap") {
        data = fixtures::text("P4\n3 2\n");
        data.push_back(0b1010'0000);  // row 1: black, white, black
        data.push_back(0b0110'0000);  // row 2: white, black, black
        const Rgba k{0, 0, 0, 255};
        const Rgba wh{255, 255, 255, 255};
        s.expected = {k, wh, k, wh, k, k};
        name = "known.pbm";
    } else if (form == "P6 16-bit colour") {
        data = fixtures::text("P6\n3 2\n65535\n");
        for (const auto& p : kPixels) {
            for (int c = 0; c < 3; ++c) {
                data.push_back(p[static_cast<std::size_t>(c)]);  // high byte = the 8-bit value, low byte the same
                data.push_back(p[static_cast<std::size_t>(c)]);
            }
        }
        s.expected = kPixels;
    } else {
        throw std::runtime_error("unknown Netpbm form " + form);
    }
    s.file = write(w, name, data);
});
const Step pbm_then("it decodes to exactly those pixels", [](World& w, const StepArgs&) {
    auto& s = st(w);
    const auto i = decode_file(s.file, 100);
    expect(i.width == 3 && i.height == 2, "wrong size");
    for (int y = 0; y < 2; ++y) {
        for (int x = 0; x < 3; ++x) {
            expect_pixel(i, x, y, s.expected.at(static_cast<std::size_t>(y * 3 + x)));
        }
    }
});

const Step pbm_text("a P1 text bitmap with comments decodes with 1 as black", [](World& w, const StepArgs&) {
    const auto i = decode_file(write(w, "t.pbm", fixtures::text("P1\n# a comment\n2 1\n# another\n10\n")), 100);
    expect_pixel(i, 0, 0, {0, 0, 0, 255});
    expect_pixel(i, 1, 0, {255, 255, 255, 255});
});
const Step pgm_text("a P2 text grey file decodes with its max value applied", [](World& w, const StepArgs&) {
    const auto i = decode_file(write(w, "t.pgm", fixtures::text("P2 2 1 15\n15 0")), 100);
    expect_pixel(i, 0, 0, {255, 255, 255, 255});
    expect_pixel(i, 1, 0, {0, 0, 0, 255});
});
const Step pbm_few("a Netpbm file with too few pixels decodes to nothing", [](World& w, const StepArgs&) {
    expect(!img::decode(write(w, "cut.ppm", fixtures::netpbm("P6\n4 4\n255\n", Bytes(10, 0))), 100).has_value(),
           "a picture came out");
});

const Step pbm_big("a {int}×{int} P6 file", [](World& w, const StepArgs& a) {
    const int pw = static_cast<int>(a.integer(0));
    const int ph = static_cast<int>(a.integer(1));
    Bytes px(static_cast<std::size_t>(pw) * static_cast<std::size_t>(ph) * 3, 0);
    for (std::size_t i = 0; i < px.size(); i += 3) {
        px[i] = static_cast<std::uint8_t>(
            (i / 3) % static_cast<std::size_t>(pw) < static_cast<std::size_t>(pw / 2) ? 255 : 0);
    }
    st(w).file =
        write(w, "big.ppm", fixtures::netpbm("P6\n" + std::to_string(pw) + " " + std::to_string(ph) + "\n255\n", px));
});
const Step image_size("the image is {int}×{int}", [](World& w, const StepArgs& a) {
    const auto& i = st(w).image;
    expect(i.has_value() && i->width == a.integer(0) && i->height == a.integer(1), "wrong size");
});

const Step jp2_truncated("a truncated JP2 decodes to nothing", [](World& w, const StepArgs&) {
    Bytes whole;
    {
        std::ifstream in(copy_fixture(w, "big.jp2"), std::ios::binary);
        whole.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    }
    whole.resize(60);
    expect(!img::decode(write(w, "cut.jp2", whole), 100).has_value(), "a picture came out");
});
const Step jp2_text("a text file named {string} decodes to nothing", [](World& w, const StepArgs& a) {
    expect(!img::decode(write(w, a.str(0), fixtures::text("not an image")), 100).has_value(), "a picture came out");
    expect(!img::decode(write(w, "named.jp2", fixtures::text("not an image")), 100).has_value(), "a picture came out");
});
const Step pbm_claim("a Netpbm header claiming {int}×{int} px decodes to nothing without allocating it",
                     [](World& w, const StepArgs& a) {
                         const std::string header = "P6\n" + a.str(0) + " " + a.str(1) + "\n255\n";
                         expect(!img::decode(write(w, "claim.ppm", fixtures::text(header)), 100).has_value(),
                                "a picture came out");
                         expect(!img::decode(write(w, "claim2.ppm", fixtures::text(header)), 2'000'000).has_value(),
                                "a picture came out");
                     });

class FailingDecoder final : public img::CommonDecoder {
public:
    std::optional<img::CommonDecoded> decode(img::Source&, int) override { throw std::runtime_error("the decoder broke"); }
};

const Step crash_given("a file that makes its decoder fail internally", [](World& w, const StepArgs&) {
    auto& s = st(w);
    s.saved = img::common_decoder();
    img::set_common_decoder(std::make_shared<FailingDecoder>());
    s.swapped = true;
    s.file = write(w, "crash.png", fixtures::png(4, 4, 1, 2, 3));
});
const Step crash_then("decoding it gives nothing and the app keeps running", [](World& w, const StepArgs&) {
    auto& s = st(w);
    expect(!img::decode(s.file, 96).has_value(), "a picture came out");
    img::set_common_decoder(s.saved);  // the same process goes on decoding
    s.swapped = false;
    expect(img::decode(s.file, 96).has_value(), "decoding does not work after a failure");
});

}  // namespace
