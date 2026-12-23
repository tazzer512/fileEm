// Writes the seed corpus of the fuzz targets from the test fixtures: fuzz_seeds <dir> makes
// <dir>/psd, raw, netpbm, jpeg2000, tracker and sid (the OpenJPEG test files are copied from <testdata>).
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>

#include "fixtures.h"

namespace fs = std::filesystem;
using namespace fileem::fixtures;

namespace {
int count = 0;
void put(const fs::path& dir, const std::string& name, const Bytes& data) {
    fs::create_directories(dir);
    std::ofstream out(dir / name, std::ios::binary);
    out.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
    ++count;
}
}  // namespace

int main(int argc, char** argv) {
    if (argc < 3) {
        std::cerr << "usage: fuzz_seeds <out dir> <tests/data dir>\n";
        return 2;
    }
    const fs::path out = argv[1];
    // Photoshop
    const auto rgb = [](std::uint32_t w, std::uint32_t h, std::uint16_t compression, std::uint16_t version) {
        Psd d;
        d.width = w;
        d.height = h;
        d.compression = compression;
        d.version = version;
        d.planes = {plane(w, h, [](int x, int) { return x * 7; }), plane(w, h, [](int, int y) { return y * 11; }),
                    plane(w, h, [](int, int) { return 9; })};
        return d;
    };
    put(out / "psd", "raw.psd", psd(rgb(8, 6, 0, 1)));
    put(out / "psd", "rle.psd", psd(rgb(40, 30, 1, 1)));
    put(out / "psd", "rle.psb", psd(rgb(40, 30, 1, 2)));
    Psd cmyk = rgb(4, 4, 1, 1);
    cmyk.mode = 4;
    cmyk.planes.push_back(plane(4, 4, [](int, int) { return 200; }));
    put(out / "psd", "cmyk.psd", psd(cmyk));
    Psd grey16;
    grey16.mode = 1;
    grey16.depth = 16;
    grey16.width = 4;
    grey16.height = 2;
    grey16.planes = {Bytes(16, 0x55)};
    put(out / "psd", "grey16.psd", psd(grey16));
    Psd bitmap;
    bitmap.mode = 0;
    bitmap.depth = 1;
    bitmap.width = 16;
    bitmap.height = 2;
    bitmap.planes = {Bytes(4, 0xa5)};
    put(out / "psd", "bitmap.psd", psd(bitmap));
    Psd indexed;
    indexed.mode = 2;
    indexed.width = 2;
    indexed.height = 2;
    indexed.color_data = Bytes(768, 3);
    indexed.planes = {Bytes{0, 1, 2, 3}};
    put(out / "psd", "indexed.psd", psd(indexed));
    Psd thumb = rgb(2, 2, 2, 1);
    thumb.resources = psd_jpeg_thumbnail(fake_jpeg(16, 8));
    put(out / "psd", "thumbnail.psd", psd(thumb));
    // camera raw
    put(out / "raw", "a.cr2", cr2(fake_jpeg(640, 480), fake_jpeg(160, 120), 6));
    put(out / "raw", "a.cr3", cr3(fake_jpeg(162, 108), 8));
    put(out / "raw", "a.raf", raf(with_exif_orientation(fake_jpeg(90, 60), 3)));
    Ifd sub;
    sub.data(0x201, 0x202, fake_jpeg(300, 200));
    Ifd ifd0;
    ifd0.short_value(0x112, 6).sub_ifd(1);
    put(out / "raw", "big-endian.nef", tiff(true, 42, {ifd0, sub}));
    Ifd rw2;
    rw2.undefined(0x2e, fake_jpeg(120, 80));
    put(out / "raw", "a.rw2", tiff(false, 0x55, {rw2}));
    Ifd loop;
    loop.data(0x201, 0x202, fake_jpeg(50, 40)).next(0);
    put(out / "raw", "loop.cr2", tiff(false, 42, {loop}));
    put(out / "raw", "exif.jpg", with_exif_orientation(fake_jpeg(20, 10), 8));
    // Netpbm
    put(out / "tracker", "a.mod", protracker_mod("seed", 8));
    put(out / "tracker", "a.med", octamed_mmd0(8));
    put(out / "sid", "a.sid", psid("seed", "fuzz", "2026", 2));
    put(out / "tga", "plain.tga", tga(6, 4, 0xc83c14, false));
    put(out / "tga", "packed.tga", tga(200, 4, 0xc83c14, true));
    put(out / "tga", "palette.tga", {0, 1, 1, 0, 0, 2, 0, 24, 0, 0, 0, 0, 2, 0, 1, 0, 8, 0x30, 0, 0, 255, 255, 0, 0, 0, 1});
    put(out / "svg", "a.svg", text("<!DOCTYPE svg [<!ENTITY n \"x\">]><svg><style>.a{fill:url(#p)}</style><pattern id=\"p\"><rect/>"
                                   "</pattern><use href=\"#p\"/><image xlink:href=\"a.png\" fill='url(#p)'/></svg>"));
    put(out / "netpbm", "a.ppm", netpbm("P6\n2 1\n255\n", {255, 0, 0, 0, 0, 255}));
    put(out / "netpbm", "t.ppm", text("P3\n# made by hand\n2 1\n255\n255 0 0  0 0 255\n"));
    put(out / "netpbm", "g16.pgm", netpbm("P5\n2 1\n65535\n", {0xc8, 0xc8, 0, 0}));
    put(out / "netpbm", "b.pbm", netpbm("P4\n9 2\n", {0x40, 0x80, 0xff, 0x00}));
    put(out / "netpbm", "t.pbm", text("P1 2 1\n10"));
    put(out / "netpbm", "t.pgm", text("P2 2 1 15\n15 0"));
    put(out / "netpbm", "claim.ppm", text("P6\n2000000000 2000000000\n255\n"));
    // JPEG 2000: OpenJPEG's files
    const fs::path jp2 = fs::path(argv[2]) / "jpeg2000";
    for (const auto& e : fs::directory_iterator(jp2)) {
        fs::create_directories(out / "jpeg2000");
        fs::copy_file(e.path(), out / "jpeg2000" / e.path().filename(), fs::copy_options::overwrite_existing);
        ++count;
    }
    std::cout << count << " seeds written to " << out << "\n";
    return 0;
}
