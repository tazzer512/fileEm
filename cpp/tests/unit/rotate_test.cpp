// Turning a picture in the preview and keeping it: the EXIF orientation algebra, the lossless JPEG change, the EXIF
// facts of the image information, re-encoding PNG/BMP and replacing the file in one step.
#include <QBuffer>
#include <QImage>
#include <QImageWriter>
#include <catch2/catch_test_macros.hpp>
#include <algorithm>
#include <cstring>
#include <fstream>
#include <map>
#include <stdexcept>

#include "../fixtures/fixtures_qt.h"
#include "core/file_entry.h"
#include "img/decode.h"
#include "img/exif.h"
#include "img/image.h"
#include "img/info.h"
#include "img/qt_decoder.h"
#include "img/qt_rotate.h"
#include "img/raw.h"
#include "img/rotate.h"
#include "ops/io_error.h"
#include "ops/rewrite.h"
#include "qt_app.h"
#include "temp_dir.h"

#include <unistd.h>

using namespace fileem;
using fileem::testing::TempDir;
namespace fs = std::filesystem;
using Bytes = std::vector<std::uint8_t>;

namespace {

Bytes read_file(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

void write_file(const fs::path& p, const Bytes& b) {
    std::ofstream(p, std::ios::binary).write(reinterpret_cast<const char*>(b.data()), static_cast<std::streamsize>(b.size()));
}

/// A 4 x 2 picture with every pixel different, to tell all eight orientations apart.
img::Image numbered() {
    Bytes px;
    for (int i = 0; i < 8; ++i) {
        px.insert(px.end(), {static_cast<std::uint8_t>(i * 30), static_cast<std::uint8_t>(255 - i * 30), 7, 255});
    }
    return img::Image(px, 4, 2);
}

img::Image turned_cw(img::Image image, int quarters) {
    for (int i = 0; i < ((quarters % 4) + 4) % 4; ++i) {
        image = img::oriented(std::move(image), 6);
    }
    return image;
}

/// Builds a TIFF (Exif) block: IFDs of entries, values longer than 4 bytes in a data area after each IFD.
class TiffBuilder {
public:
    explicit TiffBuilder(bool big) : big_(big) {
        b_ = {big ? std::uint8_t('M') : std::uint8_t('I'), big ? std::uint8_t('M') : std::uint8_t('I')};
        put16(42);
        put32(8);
    }
    struct Entry {
        std::uint16_t tag, type;
        std::uint32_t count;
        Bytes data;  // already in the block's byte order
    };
    Bytes u16(std::uint16_t v) const { return big_ ? Bytes{std::uint8_t(v >> 8), std::uint8_t(v)} : Bytes{std::uint8_t(v), std::uint8_t(v >> 8)}; }
    Bytes u32(std::uint32_t v) const {
        Bytes hi = u16(static_cast<std::uint16_t>(v >> 16)), lo = u16(static_cast<std::uint16_t>(v));
        Bytes out = big_ ? hi : lo;
        const Bytes& rest = big_ ? lo : hi;
        out.insert(out.end(), rest.begin(), rest.end());
        return out;
    }
    Bytes rational(std::uint32_t n, std::uint32_t d) const {
        Bytes out = u32(n);
        const Bytes den = u32(d);
        out.insert(out.end(), den.begin(), den.end());
        return out;
    }
    static Entry ascii(std::uint16_t tag, const std::string& s) {
        Bytes d(s.begin(), s.end());
        d.push_back(0);
        return {tag, 2, static_cast<std::uint32_t>(d.size()), d};
    }
    /// Writes an IFD at the end (word-aligned) and returns its offset; `next` is patched in later with link().
    std::size_t ifd(const std::vector<Entry>& entries) {
        if (b_.size() % 2) {
            b_.push_back(0);
        }
        const std::size_t at = b_.size();
        put16(static_cast<std::uint16_t>(entries.size()));
        const std::size_t data_at = at + 2 + entries.size() * 12 + 4;
        Bytes data;
        for (const Entry& e : entries) {
            put16(e.tag);
            put16(e.type);
            put32(e.count);
            if (e.data.size() <= 4) {
                Bytes v = e.data;
                v.resize(4, 0);
                b_.insert(b_.end(), v.begin(), v.end());
            } else {
                put32(static_cast<std::uint32_t>(data_at + data.size()));
                data.insert(data.end(), e.data.begin(), e.data.end());
                if (data.size() % 2) {
                    data.push_back(0);
                }
            }
        }
        next_at_[at] = b_.size();
        put32(0);
        b_.insert(b_.end(), data.begin(), data.end());
        return at;
    }
    void link(std::size_t from_ifd, std::size_t to) {
        const Bytes v = u32(static_cast<std::uint32_t>(to));
        std::memcpy(&b_[next_at_.at(from_ifd)], v.data(), 4);
    }
    /// Patches a LONG entry's value (an IFD pointer) of the IFD at `ifd_at`, entry `index`.
    void set_long(std::size_t ifd_at, std::size_t index, std::uint32_t value) {
        const Bytes v = u32(value);
        std::memcpy(&b_[ifd_at + 2 + index * 12 + 8], v.data(), 4);
    }
    const Bytes& bytes() const { return b_; }

private:
    void put16(std::uint16_t v) {
        const Bytes x = u16(v);
        b_.insert(b_.end(), x.begin(), x.end());
    }
    void put32(std::uint32_t v) {
        const Bytes x = u32(v);
        b_.insert(b_.end(), x.begin(), x.end());
    }
    bool big_;
    Bytes b_;
    std::map<std::size_t, std::size_t> next_at_;
};

/// `jpeg` with an Exif segment holding `tiff` right after SOI.
Bytes with_exif(const Bytes& jpeg, const Bytes& tiff) {
    const std::size_t len = 2 + 6 + tiff.size();
    Bytes seg = {0xff, 0xe1, static_cast<std::uint8_t>(len >> 8), static_cast<std::uint8_t>(len), 'E', 'x', 'i', 'f', 0, 0};
    seg.insert(seg.end(), tiff.begin(), tiff.end());
    Bytes out(jpeg.begin(), jpeg.begin() + 2);
    out.insert(out.end(), seg.begin(), seg.end());
    out.insert(out.end(), jpeg.begin() + 2, jpeg.end());
    return out;
}

/// A camera-like Exif block: IFD0 (Make, Model, Software, the Exif IFD) without an orientation, an Exif IFD, IFD1.
Bytes camera_tiff(bool big) {
    TiffBuilder t(big);
    const std::size_t ifd0 = t.ifd({TiffBuilder::ascii(0x010f, "Canon"), TiffBuilder::ascii(0x0110, "Canon EOS R6"),
                                    TiffBuilder::ascii(0x0131, "Firmware 1.8"), {0x8769, 4, 1, t.u32(0)}});
    const std::size_t sub =
        t.ifd({{0x829a, 5, 1, t.rational(1, 250)}, {0x829d, 5, 1, t.rational(28, 10)}, {0x8827, 3, 1, t.u16(400)},
               TiffBuilder::ascii(0x9003, "2024:05:01 12:30:00"), {0x920a, 5, 1, t.rational(50, 1)},
               TiffBuilder::ascii(0xa434, "RF24-105mm F4 L IS USM"), {0x8822, 3, 1, t.u16(3)},
               {0x9204, 10, 1, t.rational(static_cast<std::uint32_t>(-1), 3)}, {0x9207, 3, 1, t.u16(5)},
               {0x9209, 3, 1, t.u16(0x10)}, {0xa403, 3, 1, t.u16(0)}, {0xa405, 3, 1, t.u16(80)}});
    t.set_long(ifd0, 3, static_cast<std::uint32_t>(sub));
    const std::size_t ifd1 = t.ifd({{0x0201, 4, 1, t.u32(1234)}});
    t.link(ifd0, ifd1);
    return t.bytes();
}

const std::vector<img::exif::Field> CAMERA_FIELDS = {
    {"Camera", "Canon EOS R6"},
    {"Lens", "RF24-105mm F4 L IS USM"},
    {"Date taken", "2024-05-01 12:30:00"},
    {"Shutter speed", "1/250 s"},
    {"Aperture", "f/2.8"},
    {"ISO", "400"},
    {"Exposure compensation", "-0.3 EV"},
    {"Focal length", "50 mm (80 mm in 35 mm film)"},
    {"Exposure program", "Aperture priority"},
    {"Metering", "Multi-segment"},
    {"Flash", "Did not fire"},
    {"White balance", "Auto"},
    {"Software", "Firmware 1.8"},
};

}  // namespace

namespace Catch {
template <>
struct StringMaker<img::exif::Field> {
    static std::string convert(const img::exif::Field& f) { return f.label + "=" + f.value; }
};
}  // namespace Catch

TEST_CASE("turning an EXIF orientation further matches turning the picture it shows", "[img][rotate]") {
    const img::Image src = numbered();
    for (int o = 1; o <= 8; ++o) {
        for (int q = -5; q <= 5; ++q) {
            INFO("orientation " << o << ", quarters " << q);
            CHECK(img::oriented(src, img::rotation::compose(o, q)) == turned_cw(img::oriented(src, o), q));
        }
    }
    CHECK(img::rotation::compose(0, 1) == 6);   // no orientation counts as upright
    CHECK(img::rotation::compose(42, -1) == 8);
}

TEST_CASE("a JPEG without Exif gets one with the orientation, after its JFIF header, pixels untouched", "[img][rotate]") {
    testing::qt_app();
    img::install_qt_decoder();
    const Bytes jpeg = fixtures::jpeg(40, 20);
    REQUIRE(img::raw::exif_orientation(jpeg) == 0);
    const auto out = img::rotation::jpeg_with_orientation(jpeg, 6);
    REQUIRE(out);
    CHECK(img::raw::exif_orientation(*out) == 6);
    CHECK(out->size() == jpeg.size() + 36);
    CHECK(std::search(out->begin(), out->end(), jpeg.begin() + 20, jpeg.end()) != out->end());  // the scan as it was
    if (jpeg[2] == 0xff && jpeg[3] == 0xe0) {
        CHECK(((*out)[2] == 0xff && (*out)[3] == 0xe0));  // JFIF stays first
    }

    TempDir tmp;
    write_file(tmp.path() / "a.jpg", *out);
    const auto shown = img::decode(tmp.path() / "a.jpg", 100);
    REQUIRE(shown);
    CHECK(shown->width == 20);
    CHECK(shown->height == 40);
    CHECK(shown->pixel(10, 5)[0] > 200);  // the red left half is on top now
    CHECK(shown->pixel(10, 35)[0] < 60);
}

TEST_CASE("an Exif block without an orientation gets one and keeps everything else where it was", "[img][rotate]") {
    testing::qt_app();
    for (const bool big : {true, false}) {
        INFO((big ? "big endian" : "little endian"));
        const Bytes jpeg = with_exif(fixtures::jpeg(40, 20), camera_tiff(big));
        REQUIRE(img::raw::exif_orientation(jpeg) == 0);
        REQUIRE(img::exif::fields(jpeg) == CAMERA_FIELDS);
        const auto out = img::rotation::jpeg_with_orientation(jpeg, 8);
        REQUIRE(out);
        CHECK(img::raw::exif_orientation(*out) == 8);
        CHECK(img::exif::fields(*out) == CAMERA_FIELDS);  // the Exif IFD and its values were not moved
        // set again: now in place, the size stays
        const auto again = img::rotation::jpeg_with_orientation(*out, 3);
        REQUIRE(again);
        CHECK(again->size() == out->size());
        CHECK(img::raw::exif_orientation(*again) == 3);
    }
}

TEST_CASE("a JPEG whose structure can't be changed safely is left alone", "[img][rotate]") {
    testing::qt_app();
    const Bytes jpeg = fixtures::jpeg(40, 20);
    CHECK_FALSE(img::rotation::jpeg_with_orientation(fixtures::png(4, 4, 1, 2, 3), 6));  // not a JPEG
    CHECK_FALSE(img::rotation::jpeg_with_orientation(Bytes(jpeg.begin(), jpeg.begin() + 10), 6));  // cut off
    CHECK_FALSE(img::rotation::jpeg_with_orientation(jpeg, 9));
    // an Exif block whose IFD0 points past its end
    TiffBuilder t(true);
    t.ifd({TiffBuilder::ascii(0x010f, "Canon")});
    Bytes tiff = t.bytes();
    tiff[4] = 0x7f;
    CHECK_FALSE(img::rotation::jpeg_with_orientation(with_exif(jpeg, tiff), 6));
    // an Exif block so full that IFD0 again would grow the segment past 64 KB
    TiffBuilder full(false);
    full.ifd({TiffBuilder::ascii(0x010f, std::string(65480, 'x'))});
    CHECK_FALSE(img::rotation::jpeg_with_orientation(with_exif(jpeg, full.bytes()), 6));
}

TEST_CASE("hostile Exif offsets give fewer facts, never a crash", "[img][exif]") {
    testing::qt_app();
    TiffBuilder t(true);
    const std::size_t ifd0 = t.ifd({TiffBuilder::ascii(0x0110, "Model X"), {0x8769, 4, 1, t.u32(0x7ffffff0)}});
    (void)ifd0;
    Bytes tiff = t.bytes();
    CHECK(img::exif::fields(with_exif(fixtures::jpeg(8, 8), tiff)) == std::vector<img::exif::Field>{{"Camera", "Model X"}});
    tiff[8] = 0xff;  // an entry count far past the block
    tiff[9] = 0xff;
    CHECK(img::exif::fields(with_exif(fixtures::jpeg(8, 8), tiff)).empty());
    CHECK(img::exif::fields(fixtures::png(4, 4, 1, 2, 3)).empty());
    CHECK(img::exif::fields({}).empty());
}

TEST_CASE("the camera settings: APEX values stand in, flash and compensation in words", "[img][exif]") {
    for (const bool big : {false, true}) {
        INFO((big ? "MM" : "II"));
        TiffBuilder t(big);
        const std::size_t ifd0 = t.ifd({TiffBuilder::ascii(0x0110, "Model X"), {0x8769, 4, 1, t.u32(0)}});
        // no ExposureTime / FNumber: ShutterSpeedValue 8 (1/256 s) and ApertureValue 4 (f/4)
        const std::size_t sub = t.ifd({{0x9201, 10, 1, t.rational(8, 1)}, {0x9202, 5, 1, t.rational(4, 1)},
                                       {0x9204, 10, 1, t.rational(2, 3)}, {0x9209, 3, 1, t.u16(0x19)},
                                       {0x920a, 5, 1, t.rational(35, 1)}, {0xa405, 3, 1, t.u16(35)}});
        t.set_long(ifd0, 1, static_cast<std::uint32_t>(sub));
        const std::vector<img::exif::Field> want = {
            {"Camera", "Model X"},       {"Shutter speed", "1/256 s"}, {"Aperture", "f/4.0"},
            {"Exposure compensation", "+0.7 EV"}, {"Focal length", "35 mm"},  {"Flash", "Fired, auto"},
        };
        CHECK(img::exif::fields(with_exif(fixtures::jpeg(8, 8), t.bytes())) == want);
        // a TIFF-based file (TIFF, most camera raws) is its own EXIF block
        CHECK(img::exif::fields(t.bytes()) == want);
    }
}

TEST_CASE("a long exposure, no compensation and no flash read as a camera shows them", "[img][exif]") {
    TiffBuilder t(false);
    const std::size_t ifd0 = t.ifd({{0x8769, 4, 1, t.u32(0)}});
    const std::size_t sub = t.ifd({{0x829a, 5, 1, t.rational(5, 2)}, {0x9204, 10, 1, t.rational(0, 1)},
                                   {0x9209, 3, 1, t.u16(0x20)}, {0x9207, 3, 1, t.u16(99)}, {0xa403, 3, 1, t.u16(1)}});
    t.set_long(ifd0, 0, static_cast<std::uint32_t>(sub));
    const std::vector<img::exif::Field> want = {
        {"Shutter speed", "2.5 s"}, {"Exposure compensation", "0 EV"}, {"Flash", "No flash"}, {"White balance", "Manual"},
    };
    CHECK(img::exif::fields(t.bytes()) == want);  // an unknown metering mode is left out
}

TEST_CASE("the image information: a summary line and the popup's rows", "[img][info]") {
    testing::qt_app();
    TempDir tmp;
    const fs::path p = tmp.path() / "photo.JPG";
    Bytes jpeg = *img::rotation::jpeg_with_orientation(with_exif(fixtures::jpeg(40, 20), camera_tiff(false)), 6);
    write_file(p, jpeg);
    const FileEntry e = FileEntry::read(p);
    const img::info::Info info = img::info::describe(e, 20, 40, jpeg);
    CHECK(info.summary.rfind("20 × 40 · JPEG · ", 0) == 0);
    std::map<std::string, std::string> rows;
    for (const auto& r : info.rows) {
        rows[r.label] = r.value;
    }
    CHECK(rows["Dimensions"] == "20 × 40 pixels (0.0 megapixels)");
    CHECK(rows["Orientation"] == "Turned clockwise");
    CHECK(rows["Camera"] == "Canon EOS R6");
    CHECK(rows["ISO"] == "400");
    CHECK(rows.count("File size") == 1);
    CHECK(rows.count("Folder") == 1);
    // a PNG: no EXIF rows
    write_file(tmp.path() / "a.png", fixtures::png(3, 2, 1, 2, 3));
    const auto png = img::info::describe(FileEntry::read(tmp.path() / "a.png"), 3, 2, read_file(tmp.path() / "a.png"));
    CHECK(png.summary.rfind("3 × 2 · PNG · ", 0) == 0);
    for (const auto& r : png.rows) {
        CHECK(r.label != "Camera");
    }
}

TEST_CASE("a PNG or BMP is saved turned, pixel for pixel; other types are refused", "[img][rotate]") {
    testing::qt_app();
    TempDir tmp;
    QImage two(2, 1, QImage::Format_RGB32);
    two.setPixel(0, 0, qRgb(255, 0, 0));
    two.setPixel(1, 0, qRgb(0, 0, 255));
    for (const char* ext : {"png", "bmp"}) {
        INFO(ext);
        const fs::path p = tmp.path() / (std::string("a.") + ext);
        REQUIRE(two.save(QString::fromStdString(p.string()), ext));
        const Bytes turned = img::rotated_file(p, 1);
        const QImage back = QImage::fromData(turned.data(), static_cast<int>(turned.size()), ext);
        REQUIRE(back.size() == QSize(1, 2));
        CHECK(back.pixel(0, 0) == qRgb(255, 0, 0));  // clockwise: the left pixel goes on top
        CHECK(back.pixel(0, 1) == qRgb(0, 0, 255));
        const Bytes ccw = img::rotated_file(p, -1);
        const QImage back_ccw = QImage::fromData(ccw.data(), static_cast<int>(ccw.size()), ext);
        CHECK(back_ccw.pixel(0, 0) == qRgb(0, 0, 255));
    }
    write_file(tmp.path() / "a.gif", Bytes{'G', 'I', 'F'});
    CHECK_THROWS_AS(img::rotated_file(tmp.path() / "a.gif", 1), std::runtime_error);
    CHECK(img::can_save_rotation("JPG"));
    CHECK_FALSE(img::can_save_rotation("psd"));
    // a PNG claiming a size past the decode limit is refused before anything is allocated
    write_file(tmp.path() / "big.png", fixtures::png_claiming(60000, 60000));
    CHECK_THROWS_AS(img::rotated_file(tmp.path() / "big.png", 1), std::runtime_error);
}

TEST_CASE("a JPEG is saved turned without re-encoding: only its orientation changes", "[img][rotate]") {
    testing::qt_app();
    TempDir tmp;
    const fs::path p = tmp.path() / "a.jpg";
    const Bytes jpeg = with_exif(fixtures::jpeg(40, 20), camera_tiff(true));
    write_file(p, jpeg);
    const Bytes once = img::rotated_file(p, 1);
    CHECK(img::raw::exif_orientation(once) == 6);
    write_file(p, once);
    const Bytes back = img::rotated_file(p, -1);
    CHECK(img::raw::exif_orientation(back) == 1);
    CHECK(img::exif::fields(back) == CAMERA_FIELDS);
}

// ---- replacing the file ----

namespace {
void failing_hook(const fs::path&) {
    throw ops::IoError("disk full");
}
std::size_t part_files(const fs::path& dir) {
    std::size_t n = 0;
    for (const auto& e : fs::directory_iterator(dir)) {
        n += e.path().filename().string().rfind(".fileem-", 0) == 0 ? 1 : 0;
    }
    return n;
}
}  // namespace

TEST_CASE("rewriting a file replaces its contents in one step and keeps its permissions", "[ops][rewrite]") {
    TempDir tmp;
    const fs::path p = tmp.path() / "a.bin";
    write_file(p, Bytes{1, 2, 3});
    fs::permissions(p, fs::perms::owner_read | fs::perms::owner_write | fs::perms::group_read);
    const auto before = fs::status(p).permissions();
    ops::rewrite_file(p, Bytes{9, 8, 7, 6});
    CHECK(read_file(p) == Bytes{9, 8, 7, 6});
    CHECK(fs::status(p).permissions() == before);
    CHECK(part_files(tmp.path()) == 0);
}

TEST_CASE("a rewrite that fails before the swap leaves the original and no temp file", "[ops][rewrite]") {
    TempDir tmp;
    const fs::path p = tmp.path() / "a.bin";
    write_file(p, Bytes{1, 2, 3});
    ops::set_rewrite_hook_for_tests(&failing_hook);
    struct Reset {
        ~Reset() { ops::set_rewrite_hook_for_tests(nullptr); }
    } reset;
    CHECK_THROWS_AS(ops::rewrite_file(p, Bytes{9, 9}), ops::IoError);
    CHECK(read_file(p) == Bytes{1, 2, 3});
    CHECK(part_files(tmp.path()) == 0);
}

TEST_CASE("a new file takes a free name and appears complete or not at all", "[ops][rewrite]") {
    TempDir tmp;
    write_file(tmp.path() / "shot.png", Bytes{1});
    const fs::path first = ops::write_new_file(tmp.path(), "shot.png", Bytes{5, 6, 7});
    CHECK(first == tmp.path() / "shot (2).png");
    CHECK(read_file(tmp.path() / "shot.png") == Bytes{1});  // never replaced
    CHECK(read_file(first) == Bytes{5, 6, 7});
    CHECK(ops::write_new_file(tmp.path(), "new.png", Bytes{8}) == tmp.path() / "new.png");
    CHECK(read_file(tmp.path() / "new.png") == Bytes{8});
    CHECK(part_files(tmp.path()) == 0);

    // a failure before the file appears leaves no file and no temp file
    ops::set_rewrite_hook_for_tests(&failing_hook);
    struct Reset {
        ~Reset() { ops::set_rewrite_hook_for_tests(nullptr); }
    } reset;
    CHECK_THROWS_AS(ops::write_new_file(tmp.path(), "late.png", Bytes{9}), ops::IoError);
    CHECK_FALSE(fs::exists(tmp.path() / "late.png"));
    CHECK(part_files(tmp.path()) == 0);
    // a folder that isn't there: an error, nothing written
    CHECK_THROWS_AS(ops::write_new_file(tmp.path() / "gone", "x.png", Bytes{1}), ops::IoError);
}

TEST_CASE("a read-only file is not rewritten; through a link the target changes and the link stays", "[ops][rewrite]") {
    TempDir tmp;
    const fs::path p = tmp.path() / "a.bin";
    write_file(p, Bytes{1, 2, 3});
    fs::permissions(p, fs::perms::owner_read);
    if (::geteuid() != 0) {  // root writes anything
        CHECK_THROWS_AS(ops::rewrite_file(p, Bytes{9}), ops::IoError);
        CHECK(read_file(p) == Bytes{1, 2, 3});
    }
    fs::permissions(p, fs::perms::owner_read | fs::perms::owner_write);
    fs::create_symlink(p, tmp.path() / "link.bin");
    ops::rewrite_file(tmp.path() / "link.bin", Bytes{5});
    CHECK(fs::is_symlink(tmp.path() / "link.bin"));
    CHECK(read_file(p) == Bytes{5});
    CHECK(part_files(tmp.path()) == 0);
}

TEST_CASE("a video's information: a summary with its length, and its facts", "[img][info]") {
    CHECK(img::info::clock(0) == "0:00");
    CHECK(img::info::clock(-5) == "0:00");
    CHECK(img::info::clock(5999) == "0:05");
    CHECK(img::info::clock(754000) == "12:34");
    CHECK(img::info::clock(3723000) == "1:02:03");
    testing::qt_app();
    TempDir tmp;
    const fs::path p = tmp.path() / "Holiday.MP4";
    write_file(p, Bytes(2048, 0));
    const FileEntry e = FileEntry::read(p);
    img::info::VideoFacts facts;
    facts.width = 1920;
    facts.height = 1080;
    facts.duration_ms = 65000;
    facts.frame_rate = 29.97;
    facts.video_codec = "H.264";
    facts.audio_codec = "AAC";
    const img::info::Info info = img::info::describe_video(e, facts);
    CHECK(info.summary == "1920 × 1080 · MP4 · 1:05 · 2.00 KB");
    std::map<std::string, std::string> rows;
    for (const auto& r : info.rows) {
        rows[r.label] = r.value;
    }
    CHECK(rows["Dimensions"] == "1920 × 1080 pixels");
    CHECK(rows["Duration"] == "1:05");
    CHECK(rows["Frame rate"] == "29.97 frames per second");
    CHECK(rows["Video codec"] == "H.264");
    CHECK(rows["Audio codec"] == "AAC");
    CHECK(rows.count("Folder") == 1);
    // nothing known yet: the file's own facts only
    const img::info::Info bare = img::info::describe_video(e, {});
    CHECK(bare.summary == "MP4 · 2.00 KB");
    CHECK(bare.rows.front().label == "Type");
    facts.frame_rate = 25;
    CHECK(img::info::describe_video(e, facts).rows[2].value == "25 frames per second");
}

TEST_CASE("a music file's information: a summary with its length and bit rate, and its tags", "[img][info]") {
    testing::qt_app();
    TempDir tmp;
    const fs::path p = tmp.path() / "Song.MP3";
    write_file(p, Bytes(2048, 0));
    const FileEntry e = FileEntry::read(p);
    img::info::AudioFacts facts;
    facts.title = "Lux Aeterna";
    facts.artist = "Clint Mansell";
    facts.album = "Requiem";
    facts.genre = "Soundtrack";
    facts.year = 2000;
    facts.track = 7;
    facts.duration_ms = 220000;
    facts.codec = "MP3";
    facts.bit_rate = 320000;
    facts.sample_rate = 44100;
    facts.channels = 2;
    const img::info::Info info = img::info::describe_audio(e, facts);
    CHECK(info.summary == "MP3 · 3:40 · 320 kbit/s · 2.00 KB");
    std::map<std::string, std::string> rows;
    for (const auto& r : info.rows) {
        rows[r.label] = r.value;
    }
    CHECK(info.rows.front().label == "Title");
    CHECK(rows["Title"] == "Lux Aeterna");
    CHECK(rows["Artist"] == "Clint Mansell");
    CHECK(rows["Album"] == "Requiem");
    CHECK(rows["Year"] == "2000");
    CHECK(rows["Genre"] == "Soundtrack");
    CHECK(rows["Track"] == "7");
    CHECK(rows["Duration"] == "3:40");
    CHECK(rows["Audio codec"] == "MP3");
    CHECK(rows["Bit rate"] == "320 kbit/s");
    CHECK(rows["Sample rate"] == "44.1 kHz");
    CHECK(rows["Channels"] == "Stereo");
    CHECK(rows.count("Folder") == 1);
    facts.sample_rate = 48000;
    facts.channels = 1;
    rows.clear();
    for (const auto& r : img::info::describe_audio(e, facts).rows) {
        rows[r.label] = r.value;
    }
    CHECK(rows["Sample rate"] == "48 kHz");
    CHECK(rows["Channels"] == "Mono");
    facts.channels = 6;
    CHECK(img::info::describe_audio(e, facts).rows[10].value == "6 channels");
    // nothing known yet: the file's own facts only
    const img::info::Info bare = img::info::describe_audio(e, {});
    CHECK(bare.summary == "MP3 · 2.00 KB");
    CHECK(bare.rows.front().label == "Type");
}
