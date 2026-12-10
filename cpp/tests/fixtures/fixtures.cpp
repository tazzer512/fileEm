#include "fixtures.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>

namespace fileem::fixtures {

namespace {

void put16(Bytes& b, std::uint16_t v) {
    b.push_back(static_cast<std::uint8_t>(v >> 8));
    b.push_back(static_cast<std::uint8_t>(v));
}
void put32(Bytes& b, std::uint32_t v) {
    put16(b, static_cast<std::uint16_t>(v >> 16));
    put16(b, static_cast<std::uint16_t>(v));
}
void put16le(Bytes& b, std::uint16_t v) {
    b.push_back(static_cast<std::uint8_t>(v));
    b.push_back(static_cast<std::uint8_t>(v >> 8));
}
void put32le(Bytes& b, std::uint32_t v) {
    put16le(b, static_cast<std::uint16_t>(v));
    put16le(b, static_cast<std::uint16_t>(v >> 16));
}
void append(Bytes& a, const Bytes& b) {
    a.insert(a.end(), b.begin(), b.end());
}
void append(Bytes& a, std::string_view s) {
    a.insert(a.end(), s.begin(), s.end());
}

/// The CRC-32 PNG chunks carry (bit by bit: only for test files).
std::uint32_t crc32(const std::uint8_t* data, std::size_t n) {
    std::uint32_t crc = ~0u;
    for (std::size_t i = 0; i < n; ++i) {
        crc ^= data[i];
        for (int k = 0; k < 8; ++k) {
            crc = (crc & 1) ? (crc >> 1) ^ 0xedb88320u : crc >> 1;
        }
    }
    return ~crc;
}

void png_chunk(Bytes& out, const char* type, const Bytes& body) {
    put32(out, static_cast<std::uint32_t>(body.size()));
    Bytes typed(type, type + 4);
    append(typed, body);
    append(out, typed);
    put32(out, crc32(typed.data(), typed.size()));
}

Bytes iso_box(const char* kind, const Bytes& content) {
    Bytes b;
    put32(b, static_cast<std::uint32_t>(8 + content.size()));
    append(b, std::string_view(kind, 4));
    append(b, content);
    return b;
}

Bytes hex(std::string_view s) {
    Bytes out;
    for (std::size_t i = 0; i + 1 < s.size(); i += 2) {
        out.push_back(static_cast<std::uint8_t>(std::stoi(std::string(s.substr(i, 2)), nullptr, 16)));
    }
    return out;
}

}  // namespace

Bytes text(const std::string& s) {
    return Bytes(s.begin(), s.end());
}

Bytes concat(const Bytes& a, const Bytes& b) {
    Bytes out = a;
    append(out, b);
    return out;
}

Bytes png_claiming(std::uint32_t w, std::uint32_t h) {
    Bytes out = {0x89, 'P', 'N', 'G', 0x0d, 0x0a, 0x1a, 0x0a};
    Bytes ihdr;
    put32(ihdr, w);
    put32(ihdr, h);
    append(ihdr, Bytes{8, 6, 0, 0, 0});  // 8 bits, RGBA
    png_chunk(out, "IHDR", ihdr);
    // one scanline of the 1 x 1 picture (filter 0 + RGBA) as a stored deflate block
    const Bytes line = {0, 1, 2, 3, 255};
    Bytes z = {
        0x78, 0x01, 0x01, static_cast<std::uint8_t>(line.size()), 0, static_cast<std::uint8_t>(~line.size() & 0xff),
        0xff};
    append(z, line);
    std::uint32_t a = 1;
    std::uint32_t b = 0;
    for (const auto v : line) {
        a = (a + v) % 65521;
        b = (b + a) % 65521;
    }
    put32(z, b << 16 | a);
    png_chunk(out, "IDAT", z);
    png_chunk(out, "IEND", {});
    return out;
}

Bytes bmp_claiming(std::int32_t w, std::int32_t h) {
    Bytes b = {'B', 'M'};
    put32le(b, 54);  // file size (not checked)
    put32le(b, 0);
    put32le(b, 54);  // pixel data offset
    put32le(b, 40);
    put32le(b, static_cast<std::uint32_t>(w));
    put32le(b, static_cast<std::uint32_t>(h));
    put16le(b, 1);
    put16le(b, 24);
    b.resize(160, 0);
    return b;
}

Bytes lossless_jpeg(std::uint16_t w, std::uint16_t h) {
    Bytes b = {0xff, 0xd8, 0xff, 0xc3, 0, 11, 14};
    put16(b, h);
    put16(b, w);
    append(b, Bytes{1, 1, 0x11, 0, 0xff, 0xd9});
    b.resize(64, 0);
    return b;
}

Bytes fake_jpeg(std::uint16_t w, std::uint16_t h) {
    Bytes b = {0xff, 0xd8, 0xff, 0xc0, 0, 11, 8};
    put16(b, h);
    put16(b, w);
    append(b, Bytes{1, 1, 0x11, 0, 0xff, 0xd9});
    return b;
}

Bytes with_exif_orientation(const Bytes& jpeg, std::uint16_t orientation) {
    Ifd ifd;
    ifd.short_value(0x112, orientation);
    const Bytes t = tiff(false, 42, {ifd});
    const std::size_t len = 2 + 6 + t.size();
    Bytes out(jpeg.begin(), jpeg.begin() + 2);
    append(out, Bytes{0xff, 0xe1, static_cast<std::uint8_t>(len >> 8), static_cast<std::uint8_t>(len)});
    append(out, std::string_view("Exif\0\0", 6));
    append(out, t);
    out.insert(out.end(), jpeg.begin() + 2, jpeg.end());
    return out;
}

Ifd& Ifd::short_value(std::uint16_t tag, std::uint16_t v) {
    entries_.push_back({tag, 3, 1, Entry::Number, v, {}, 0});
    return *this;
}
Ifd& Ifd::long_value(std::uint16_t tag, std::uint32_t v) {
    entries_.push_back({tag, 4, 1, Entry::Number, v, {}, 0});
    return *this;
}
Ifd& Ifd::data(std::uint16_t offset_tag, std::uint16_t length_tag, const Bytes& d) {
    entries_.push_back({offset_tag, 4, 1, Entry::Data, 0, d, 0});
    entries_.push_back({length_tag, 4, 1, Entry::Number, static_cast<std::uint32_t>(d.size()), {}, 0});
    return *this;
}
Ifd& Ifd::undefined(std::uint16_t tag, const Bytes& d) {
    entries_.push_back({tag, 7, static_cast<std::uint32_t>(d.size()), Entry::Data, 0, d, 0});
    return *this;
}
Ifd& Ifd::sub_ifd(std::size_t index) {
    entries_.push_back({0x14a, 4, 1, Entry::Sub, 0, {}, index});
    return *this;
}
Ifd& Ifd::next(std::size_t index) {
    next_ = index;
    return *this;
}

Bytes tiff(bool big_endian, std::uint16_t magic, const std::vector<Ifd>& ifds) {
    Bytes b;
    const auto u16 = [&](std::uint16_t v) { big_endian ? put16(b, v) : put16le(b, v); };
    const auto u32 = [&](std::uint32_t v) { big_endian ? put32(b, v) : put32le(b, v); };
    std::vector<std::uint32_t> at;
    std::uint32_t pos = 8;
    for (const auto& ifd : ifds) {
        at.push_back(pos);
        pos += static_cast<std::uint32_t>(2 + 12 * ifd.entries_.size() + 4);
    }
    std::map<std::pair<std::size_t, std::size_t>, std::uint32_t> data_at;
    std::vector<const Bytes*> blobs;
    for (std::size_t i = 0; i < ifds.size(); ++i) {
        for (std::size_t e = 0; e < ifds[i].entries_.size(); ++e) {
            if (ifds[i].entries_[e].kind == Ifd::Entry::Data) {
                data_at[{i, e}] = pos;
                pos += static_cast<std::uint32_t>(ifds[i].entries_[e].blob.size());
                blobs.push_back(&ifds[i].entries_[e].blob);
            }
        }
    }
    append(b, std::string_view(big_endian ? "MM" : "II"));
    u16(magic);
    u32(8);
    for (std::size_t i = 0; i < ifds.size(); ++i) {
        u16(static_cast<std::uint16_t>(ifds[i].entries_.size()));
        for (std::size_t e = 0; e < ifds[i].entries_.size(); ++e) {
            const auto& en = ifds[i].entries_[e];
            u16(en.tag);
            u16(en.type);
            u32(en.count);
            std::uint32_t v = en.number;
            if (en.kind == Ifd::Entry::Data)
                v = data_at[{i, e}];
            if (en.kind == Ifd::Entry::Sub)
                v = at.at(en.index);
            if (en.type == 3) {
                u16(static_cast<std::uint16_t>(v));
                u16(0);
            } else {
                u32(v);
            }
        }
        u32(ifds[i].next_ ? at.at(*ifds[i].next_) : 0);
    }
    for (const auto* blob : blobs) {
        append(b, *blob);
    }
    return b;
}

Bytes cr2(const Bytes& preview, const Bytes& thumbnail, std::uint16_t orientation) {
    Ifd ifd0;
    ifd0.short_value(0x103, 6).short_value(0x112, orientation).data(0x111, 0x117, preview).next(1);
    Ifd thumb;
    thumb.data(0x201, 0x202, thumbnail).next(2);
    Ifd raw;
    raw.short_value(0x103, 6).data(0x111, 0x117, lossless_jpeg(4000, 3000));
    return tiff(false, 42, {ifd0, thumb, raw});
}

Bytes raf(const Bytes& jpeg) {
    Bytes b(100, 0);
    std::memcpy(b.data(), "FUJIFILMCCD-RAW 0201FF383501", 28);
    const std::uint32_t len = static_cast<std::uint32_t>(jpeg.size());
    const std::uint8_t head[8] = {0,
                                  0,
                                  0,
                                  100,
                                  static_cast<std::uint8_t>(len >> 24),
                                  static_cast<std::uint8_t>(len >> 16),
                                  static_cast<std::uint8_t>(len >> 8),
                                  static_cast<std::uint8_t>(len)};
    std::memcpy(&b[84], head, 8);
    append(b, jpeg);
    return b;
}

Bytes cr3(const Bytes& jpeg, std::uint16_t orientation) {
    Bytes ftyp_body = text("crx ");
    append(ftyp_body, Bytes(4, 0));
    append(ftyp_body, std::string_view("crx isom"));
    Bytes out = iso_box("ftyp", ftyp_body);
    Ifd ifd;
    ifd.short_value(0x112, orientation);
    const Bytes cmt1 = iso_box("CMT1", tiff(false, 42, {ifd}));
    append(out, iso_box("moov", iso_box("uuid", concat(hex("85c0b687820f11e08111f4ce462b6a48"), cmt1))));
    Bytes prvw = {0, 0, 0, 0, 0, 1};
    put16(prvw, 1620);
    put16(prvw, 1080);
    put16(prvw, 1);
    put32(prvw, static_cast<std::uint32_t>(jpeg.size()));
    append(prvw, jpeg);
    Bytes uuid = hex("eaf42b5e1c984b88b9fbb7dc406e4d16");
    append(uuid, Bytes(8, 0));
    append(uuid, iso_box("PRVW", prvw));
    append(out, iso_box("uuid", uuid));
    append(out, iso_box("mdat", Bytes(32, 0)));
    return out;
}

Bytes pack_bits(const Bytes& row) {
    Bytes out;
    std::size_t i = 0;
    while (i < row.size()) {
        std::size_t run = 1;
        while (i + run < row.size() && row[i + run] == row[i] && run < 128) {
            ++run;
        }
        if (run >= 3) {
            out.push_back(static_cast<std::uint8_t>(1 - static_cast<int>(run)));
            out.push_back(row[i]);
            i += run;
        } else {
            const std::size_t start = i;
            while (i < row.size() && i - start < 128 &&
                   !(i + 2 < row.size() && row[i] == row[i + 1] && row[i] == row[i + 2])) {
                ++i;
            }
            out.push_back(static_cast<std::uint8_t>(i - start - 1));
            out.insert(out.end(), row.begin() + static_cast<std::ptrdiff_t>(start),
                       row.begin() + static_cast<std::ptrdiff_t>(i));
        }
    }
    return out;
}

Bytes psd(const Psd& d) {
    const std::size_t row_bytes = (static_cast<std::size_t>(d.width) * d.depth + 7) / 8;
    Bytes out = text("8BPS");
    put16(out, d.version);
    append(out, Bytes(6, 0));
    put16(out, static_cast<std::uint16_t>(d.planes.size()));
    put32(out, d.height);
    put32(out, d.width);
    put16(out, d.depth);
    put16(out, d.mode);
    put32(out, static_cast<std::uint32_t>(d.color_data.size()));
    append(out, d.color_data);
    put32(out, static_cast<std::uint32_t>(d.resources.size()));
    append(out, d.resources);
    if (d.version == 2) {
        put32(out, 0);
        put32(out, 0);  // no layers (64 bit)
    } else {
        put32(out, 0);
    }
    put16(out, d.compression);
    if (d.compression == 0) {
        for (const auto& p : d.planes)
            append(out, p);
    } else if (d.compression == 1) {
        std::vector<Bytes> rows;
        for (const auto& p : d.planes) {
            for (std::size_t at = 0; at < p.size(); at += std::max<std::size_t>(row_bytes, 1)) {
                const std::size_t end = std::min(p.size(), at + std::max<std::size_t>(row_bytes, 1));
                rows.push_back(pack_bits(
                    Bytes(p.begin() + static_cast<std::ptrdiff_t>(at), p.begin() + static_cast<std::ptrdiff_t>(end))));
            }
        }
        for (const auto& r : rows) {
            if (d.version == 2)
                put32(out, static_cast<std::uint32_t>(r.size()));
            else
                put16(out, static_cast<std::uint16_t>(r.size()));
        }
        for (const auto& r : rows)
            append(out, r);
    } else {
        append(out, Bytes{1, 2, 3, 4});  // pretend ZIP data
    }
    return out;
}

Bytes plane(std::uint32_t w, std::uint32_t h, const std::function<int(int, int)>& f) {
    Bytes p;
    p.reserve(static_cast<std::size_t>(w) * h);
    for (std::uint32_t y = 0; y < h; ++y) {
        for (std::uint32_t x = 0; x < w; ++x) {
            p.push_back(static_cast<std::uint8_t>(f(static_cast<int>(x), static_cast<int>(y))));
        }
    }
    return p;
}

Bytes psd_jpeg_thumbnail(const Bytes& data) {
    Bytes out = text("8BIM");
    put16(out, 1036);
    append(out, Bytes{0, 0});  // empty name, padded to even
    put32(out, static_cast<std::uint32_t>(28 + data.size()));
    for (const std::uint32_t v : {1u, 16u, 8u, 48u, 16u * 8u * 3u, static_cast<std::uint32_t>(data.size())}) {
        put32(out, v);  // kJpegRGB, width, height, row bytes, total, compressed size
    }
    put16(out, 24);
    put16(out, 1);
    append(out, data);
    if (data.size() % 2 == 1) {
        out.push_back(0);
    }
    return out;
}

Bytes netpbm(const std::string& header, const Bytes& pixels) {
    return concat(text(header), pixels);
}

namespace {

/// The PDF after its header; object offsets start at `base` (the file's bytes before this part).
std::string pdf_body(int pages, const std::string& title, std::uint64_t base) {
    // objects: 1 catalog, 2 page tree, 3 font, 4 info, then a page and its content stream per page
    std::vector<std::string> objects;
    std::string kids;
    for (int i = 0; i < pages; ++i) {
        kids += std::to_string(5 + 2 * i) + " 0 R ";
    }
    objects.push_back("<< /Type /Catalog /Pages 2 0 R >>");
    objects.push_back("<< /Type /Pages /Kids [" + kids + "] /Count " + std::to_string(pages) + " >>");
    objects.push_back("<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica >>");
    objects.push_back("<< /Title (" + title + ") /Producer (fileEm tests) >>");
    for (int i = 0; i < pages; ++i) {
        objects.push_back("<< /Type /Page /Parent 2 0 R /MediaBox [0 0 612 792] /Resources << /Font << /F1 3 0 R >> >> "
                          "/Contents " + std::to_string(6 + 2 * i) + " 0 R >>");
        const std::string stream = "BT /F1 48 Tf 72 700 Td (Page " + std::to_string(i + 1) + ") Tj ET";
        objects.push_back("<< /Length " + std::to_string(stream.size()) + " >>\nstream\n" + stream + "\nendstream");
    }
    std::string out;
    std::vector<std::uint64_t> offsets;
    for (std::size_t i = 0; i < objects.size(); ++i) {
        offsets.push_back(base + out.size());
        out += std::to_string(i + 1) + " 0 obj\n" + objects[i] + "\nendobj\n";
    }
    const std::uint64_t xref = base + out.size();
    out += "xref\n0 " + std::to_string(objects.size() + 1) + "\n0000000000 65535 f \n";
    for (const std::uint64_t o : offsets) {
        char line[24];
        std::snprintf(line, sizeof line, "%010llu 00000 n \n", static_cast<unsigned long long>(o));
        out += line;
    }
    out += "trailer\n<< /Size " + std::to_string(objects.size() + 1) + " /Root 1 0 R /Info 4 0 R >>\nstartxref\n" +
           std::to_string(xref) + "\n%%EOF\n";
    return out;
}

constexpr char kPdfHeader[] = "%PDF-1.4\n";

}  // namespace

namespace {

void put_be16(Bytes& out, std::size_t at, unsigned v) {
    out[at] = static_cast<std::uint8_t>(v >> 8);
    out[at + 1] = static_cast<std::uint8_t>(v);
}

void put_be32(Bytes& out, std::size_t at, std::uint32_t v) {
    for (int i = 0; i < 4; ++i) {
        out[at + static_cast<std::size_t>(i)] = static_cast<std::uint8_t>(v >> (24 - 8 * i));
    }
}

/// One cycle of a square wave, 8-bit signed: the modules' sample.
Bytes square_cycle() {
    Bytes cycle(32);
    for (std::size_t i = 0; i < cycle.size(); ++i) {
        cycle[i] = static_cast<std::uint8_t>(i < 16 ? 100 : -100);
    }
    return cycle;
}

}  // namespace

Bytes protracker_mod(const std::string& title, int rows) {
    rows = std::clamp(rows, 1, 64);
    const Bytes cycle = square_cycle();
    Bytes out(1084 + 1024, 0);
    std::copy_n(title.begin(), std::min<std::size_t>(title.size(), 20), out.begin());
    // sample 1: its name, length and loop in words, no finetune, full volume
    const std::string sample = "square";
    std::copy(sample.begin(), sample.end(), out.begin() + 20);
    put_be16(out, 20 + 22, static_cast<unsigned>(cycle.size() / 2));
    out[20 + 25] = 64;
    put_be16(out, 20 + 26, 0);
    put_be16(out, 20 + 28, static_cast<unsigned>(cycle.size() / 2));
    for (int i = 1; i < 31; ++i) {
        put_be16(out, 20 + 30 * static_cast<std::size_t>(i) + 28, 1);  // unused samples: the usual loop length 1
    }
    out[950] = 1;    // song length: one position
    out[951] = 127;  // restart (unused)
    out[952] = 0;    // pattern 0
    out[1080] = 'M';
    out[1081] = '.';
    out[1082] = 'K';
    out[1083] = '.';
    // row 0, channel 1: sample 1 at C-2 (period 428)
    const std::size_t note = 1084;
    out[note] = static_cast<std::uint8_t>((1 & 0xF0) | (428 >> 8));
    out[note + 1] = static_cast<std::uint8_t>(428 & 0xFF);
    out[note + 2] = static_cast<std::uint8_t>((1 & 0x0F) << 4);
    if (rows < 64) {
        const std::size_t brk = 1084 + static_cast<std::size_t>(rows - 1) * 16 + 4;  // channel 2: D00, the end
        out[brk + 2] = 0x0D;
    }
    out.insert(out.end(), cycle.begin(), cycle.end());
    return out;
}

Bytes octamed_mmd0(int lines) {
    lines = std::clamp(lines, 1, 256);
    const Bytes cycle = square_cycle();
    constexpr std::size_t kHeader = 52;
    constexpr std::size_t kSong = 788;
    const std::size_t song = kHeader;
    const std::size_t blocks = song + kSong;
    const std::size_t block = blocks + 4;
    const std::size_t block_size = 2 + static_cast<std::size_t>(lines) * 4 * 3;
    const std::size_t samples = block + block_size + (block_size % 2);
    const std::size_t sample = samples + 4;
    Bytes out(sample + 6 + cycle.size(), 0);
    out[0] = 'M';
    out[1] = 'M';
    out[2] = 'D';
    out[3] = '0';
    put_be32(out, 4, static_cast<std::uint32_t>(out.size()));
    put_be32(out, 8, static_cast<std::uint32_t>(song));
    put_be32(out, 16, static_cast<std::uint32_t>(blocks));
    put_be32(out, 24, static_cast<std::uint32_t>(samples));
    // the song: sample 1 loops over its whole length at full volume
    put_be16(out, song + 0, 0);
    put_be16(out, song + 2, static_cast<unsigned>(cycle.size() / 2));
    out[song + 6] = 64;
    for (std::size_t i = 1; i < 63; ++i) {
        out[song + 8 * i + 6] = 64;
    }
    put_be16(out, song + 504, 1);  // blocks
    put_be16(out, song + 506, 1);  // song length
    out[song + 508] = 0;           // block 0
    put_be16(out, song + 764, 125);  // tempo: 125 BPM
    out[song + 768] = 0x20 | 3;      // flags2: BPM mode, 4 lines a beat
    out[song + 769] = 6;             // ticks a line
    for (std::size_t i = 0; i < 16; ++i) {
        out[song + 770 + i] = 64;  // track volumes
    }
    out[song + 786] = 64;  // master volume
    out[song + 787] = 1;   // samples
    put_be32(out, blocks, static_cast<std::uint32_t>(block));
    // the block: 4 tracks; line 0, track 1: note C-2 (13) with sample 1
    out[block] = 4;
    out[block + 1] = static_cast<std::uint8_t>(lines - 1);
    out[block + 2] = 13;
    out[block + 3] = 1 << 4;
    put_be32(out, samples, static_cast<std::uint32_t>(sample));
    put_be32(out, sample, static_cast<std::uint32_t>(cycle.size()));
    put_be16(out, sample + 4, 0);  // a plain sample
    std::copy(cycle.begin(), cycle.end(), out.begin() + static_cast<std::ptrdiff_t>(sample + 6));
    return out;
}

Bytes psid(const std::string& title, const std::string& author, const std::string& released, int songs) {
    songs = std::clamp(songs, 1, 256);
    Bytes out(0x7C, 0);
    out[0] = 'P';
    out[1] = 'S';
    out[2] = 'I';
    out[3] = 'D';
    put_be16(out, 4, 2);       // version 2
    put_be16(out, 6, 0x7C);    // data offset
    put_be16(out, 8, 0);       // load address: the data's first two bytes
    put_be16(out, 0x0A, 0x1000);  // init
    put_be16(out, 0x0C, 0x102D);  // play
    put_be16(out, 0x0E, static_cast<unsigned>(songs));
    put_be16(out, 0x10, 1);    // start song
    put_be32(out, 0x12, 0);    // every song at the vertical blank
    const auto text = [&out](std::size_t at, const std::string& s) {
        std::copy_n(s.begin(), std::min<std::size_t>(s.size(), 31), out.begin() + static_cast<std::ptrdiff_t>(at));
    };
    text(0x16, title);
    text(0x36, author);
    text(0x56, released);
    put_be16(out, 0x76, 0x04 | 0x10);  // flags: PAL, MOS 6581
    // the load address ($1000, little-endian), then the code
    const Bytes code = {
        0xC9, 0x00,        // 1000 CMP #$00       song 1 (A = 0)?
        0xF0, 0x04,        // 1002 BEQ $1008
        0xA9, 0x22,        // 1004 LDA #$22       the others: 511 Hz
        0xD0, 0x02,        // 1006 BNE $100A
        0xA9, 0x11,        // 1008 LDA #$11       song 1: 255 Hz
        0x8D, 0x01, 0xD4,  // 100A STA $D401      frequency, high
        0xA9, 0x00,        // 100D LDA #$00
        0x8D, 0x00, 0xD4,  // 100F STA $D400      frequency, low
        0x8D, 0x02, 0xD4,  // 1012 STA $D402      pulse width, low
        0x8D, 0x05, 0xD4,  // 1015 STA $D405      attack / decay: at once
        0xA9, 0x08,        // 1018 LDA #$08
        0x8D, 0x03, 0xD4,  // 101A STA $D403      pulse width, high: 50 %
        0xA9, 0xF0,        // 101D LDA #$F0
        0x8D, 0x06, 0xD4,  // 101F STA $D406      sustain: full
        0xA9, 0x0F,        // 1022 LDA #$0F
        0x8D, 0x18, 0xD4,  // 1024 STA $D418      volume: full
        0xA9, 0x41,        // 1027 LDA #$41
        0x8D, 0x04, 0xD4,  // 1029 STA $D404      pulse wave, gate on
        0x60,              // 102C RTS
        0x60,              // 102D RTS            play: nothing to do
    };
    out.push_back(0x00);
    out.push_back(0x10);
    out.insert(out.end(), code.begin(), code.end());
    return out;
}

Bytes wav(int rate, int channels, double seconds, double hz,
          const std::vector<std::pair<std::string, std::string>>& tags) {
    Bytes out;
    const auto u32 = [&out](std::uint32_t v) {
        for (int i = 0; i < 4; ++i) {
            out.push_back(static_cast<std::uint8_t>(v >> (8 * i)));
        }
    };
    const auto u16 = [&out](std::uint16_t v) {
        out.push_back(static_cast<std::uint8_t>(v));
        out.push_back(static_cast<std::uint8_t>(v >> 8));
    };
    const auto tag = [&out](const std::string& id) { out.insert(out.end(), id.begin(), id.end()); };
    const auto frames = static_cast<std::uint32_t>(rate * seconds);
    const auto ch = static_cast<std::uint16_t>(channels);
    tag("RIFF");
    u32(0);  // filled in at the end
    tag("WAVE");
    tag("fmt ");
    u32(16);
    u16(1);  // PCM
    u16(ch);
    u32(static_cast<std::uint32_t>(rate));
    u32(static_cast<std::uint32_t>(rate) * ch * 2);
    u16(static_cast<std::uint16_t>(ch * 2));
    u16(16);
    if (!tags.empty()) {
        Bytes list;
        for (const auto& [id, value] : tags) {
            const std::string v = value + '\0';
            const auto size = static_cast<std::uint32_t>(v.size());
            list.insert(list.end(), id.begin(), id.end());
            for (int i = 0; i < 4; ++i) {
                list.push_back(static_cast<std::uint8_t>(size >> (8 * i)));
            }
            list.insert(list.end(), v.begin(), v.end());
            if (size % 2 != 0) {
                list.push_back(0);  // chunks are word-aligned
            }
        }
        tag("LIST");
        u32(static_cast<std::uint32_t>(list.size() + 4));
        tag("INFO");
        out.insert(out.end(), list.begin(), list.end());
    }
    tag("data");
    u32(frames * ch * 2);
    const double two_pi = 6.283185307179586;
    for (std::uint32_t f = 0; f < frames; ++f) {
        const double x = hz > 0 ? 0.5 * std::sin(two_pi * hz * f / rate) : 0.0;
        const auto sample = static_cast<std::int16_t>(x * 32767);
        for (std::uint16_t c = 0; c < ch; ++c) {
            u16(static_cast<std::uint16_t>(sample));
        }
    }
    const auto riff = static_cast<std::uint32_t>(out.size() - 8);
    for (int i = 0; i < 4; ++i) {
        out[4 + static_cast<std::size_t>(i)] = static_cast<std::uint8_t>(riff >> (8 * i));
    }
    return out;
}

Bytes pdf(int pages, const std::string& title) {
    const std::string out = kPdfHeader + pdf_body(pages, title, sizeof kPdfHeader - 1);
    return Bytes(out.begin(), out.end());
}

PaddedPdf pdf_padded(int pages, std::uint64_t padding, const std::string& title) {
    const std::string head = std::string(kPdfHeader) + "%";  // a comment: everything up to the line's end is skipped
    const std::string tail = "\n" + pdf_body(pages, title, head.size() + padding + 1);
    return {Bytes(head.begin(), head.end()), Bytes(tail.begin(), tail.end())};
}

namespace {

void le16(Bytes& b, std::uint16_t v) {
    b.push_back(static_cast<std::uint8_t>(v));
    b.push_back(static_cast<std::uint8_t>(v >> 8));
}
void le32(Bytes& b, std::uint32_t v) {
    le16(b, static_cast<std::uint16_t>(v));
    le16(b, static_cast<std::uint16_t>(v >> 16));
}
void le64(Bytes& b, std::uint64_t v) {
    le32(b, static_cast<std::uint32_t>(v));
    le32(b, static_cast<std::uint32_t>(v >> 32));
}

Bytes utf16le(const std::string& ascii_or_utf8) {
    // the tests' strings: ASCII plus a few Latin-1 letters written as UTF-8
    Bytes out;
    for (std::size_t i = 0; i < ascii_or_utf8.size(); ++i) {
        unsigned c = static_cast<unsigned char>(ascii_or_utf8[i]);
        if ((c & 0xE0) == 0xC0 && i + 1 < ascii_or_utf8.size()) {
            c = ((c & 0x1F) << 6) | (static_cast<unsigned char>(ascii_or_utf8[++i]) & 0x3F);
        }
        le16(out, static_cast<std::uint16_t>(c));
    }
    return out;
}

}  // namespace

Bytes compound_file(const std::vector<std::pair<std::string, Bytes>>& streams) {
    constexpr std::uint32_t SECTOR = 512, MINI = 64, CUTOFF = 4096;
    constexpr std::uint32_t END = 0xFFFFFFFE, FREE = 0xFFFFFFFF, FATSECT = 0xFFFFFFFD, NONE = 0xFFFFFFFF;
    struct Node {
        std::string name;
        bool storage;
        int parent;
        const Bytes* data = nullptr;
        std::vector<int> kids;
        std::uint32_t start = END;
    };
    std::vector<Node> nodes{{"Root Entry", true, -1, nullptr, {}, END}};
    const auto find_or_add = [&](int parent, const std::string& name, bool storage) {
        for (int k : nodes[static_cast<std::size_t>(parent)].kids) {
            if (nodes[static_cast<std::size_t>(k)].name == name) {
                return k;
            }
        }
        nodes.push_back({name, storage, parent, nullptr, {}, END});
        const int id = static_cast<int>(nodes.size()) - 1;
        nodes[static_cast<std::size_t>(parent)].kids.push_back(id);
        return id;
    };
    for (const auto& [path, data] : streams) {
        int parent = 0;
        std::size_t from = 0;
        for (std::size_t slash; (slash = path.find('/', from)) != std::string::npos; from = slash + 1) {
            parent = find_or_add(parent, path.substr(from, slash - from), true);
        }
        nodes[static_cast<std::size_t>(find_or_add(parent, path.substr(from), false))].data = &data;
    }
    // the mini stream and the big streams' sectors
    Bytes mini_stream;
    std::vector<std::uint32_t> mini_fat;
    std::vector<const Bytes*> big;
    std::vector<int> big_nodes;
    for (std::size_t i = 0; i < nodes.size(); ++i) {
        Node& n = nodes[i];
        if (n.storage || n.data == nullptr || n.data->empty()) {
            continue;
        }
        if (n.data->size() < CUTOFF) {
            n.start = static_cast<std::uint32_t>(mini_fat.size());
            const std::size_t count = (n.data->size() + MINI - 1) / MINI;
            for (std::size_t k = 0; k < count; ++k) {
                mini_fat.push_back(k + 1 < count ? n.start + static_cast<std::uint32_t>(k) + 1 : END);
            }
            mini_stream.insert(mini_stream.end(), n.data->begin(), n.data->end());
            mini_stream.resize(mini_fat.size() * MINI, 0);
        } else {
            big.push_back(n.data);
            big_nodes.push_back(static_cast<int>(i));
        }
    }
    const auto sectors_for = [&](std::size_t bytes) { return static_cast<std::uint32_t>((bytes + SECTOR - 1) / SECTOR); };
    const std::uint32_t dir_sectors = sectors_for(nodes.size() * 128);
    const std::uint32_t minifat_sectors = sectors_for(mini_fat.size() * 4);
    const std::uint32_t ministream_sectors = sectors_for(mini_stream.size());
    std::uint32_t big_sectors = 0;
    for (const Bytes* b : big) {
        big_sectors += sectors_for(b->size());
    }
    std::uint32_t fat_sectors = 1;
    while (fat_sectors * (SECTOR / 4) < fat_sectors + dir_sectors + minifat_sectors + ministream_sectors + big_sectors) {
        ++fat_sectors;
    }
    std::vector<std::uint32_t> fat;
    for (std::uint32_t i = 0; i < fat_sectors; ++i) {
        fat.push_back(FATSECT);
    }
    const auto run = [&](std::uint32_t count) {
        const std::uint32_t start = static_cast<std::uint32_t>(fat.size());
        for (std::uint32_t k = 0; k < count; ++k) {
            fat.push_back(k + 1 < count ? start + k + 1 : END);
        }
        return count == 0 ? END : start;
    };
    const std::uint32_t dir_start = run(dir_sectors);
    const std::uint32_t minifat_start = run(minifat_sectors);
    const std::uint32_t ministream_start = run(ministream_sectors);
    for (std::size_t i = 0; i < big.size(); ++i) {
        nodes[static_cast<std::size_t>(big_nodes[i])].start = run(sectors_for(big[i]->size()));
    }
    fat.resize(fat_sectors * (SECTOR / 4), FREE);
    nodes[0].start = ministream_start;

    Bytes out;
    // header
    static constexpr std::uint8_t magic[] = {0xD0, 0xCF, 0x11, 0xE0, 0xA1, 0xB1, 0x1A, 0xE1};
    out.insert(out.end(), std::begin(magic), std::end(magic));
    out.resize(24, 0);
    le16(out, 0x3E);
    le16(out, 3);
    le16(out, 0xFFFE);
    le16(out, 9);
    le16(out, 6);
    out.resize(44, 0);
    le32(out, fat_sectors);
    le32(out, dir_start);
    le32(out, 0);
    le32(out, CUTOFF);
    le32(out, minifat_start);
    le32(out, minifat_sectors);
    le32(out, END);
    le32(out, 0);
    for (std::uint32_t i = 0; i < 109; ++i) {
        le32(out, i < fat_sectors ? i : FREE);
    }
    for (const std::uint32_t v : fat) {
        le32(out, v);
    }
    // directory: each storage's children as a chain of right siblings
    Bytes dir;
    for (std::size_t i = 0; i < nodes.size(); ++i) {
        const Node& n = nodes[i];
        Bytes name = utf16le(n.name);
        name.resize(std::min<std::size_t>(name.size(), 62));
        const std::size_t name_bytes = name.size() + 2;
        name.resize(64, 0);
        dir.insert(dir.end(), name.begin(), name.end());
        le16(dir, static_cast<std::uint16_t>(name_bytes));
        dir.push_back(i == 0 ? 5 : n.storage ? 1 : 2);
        dir.push_back(1);  // black
        std::uint32_t right = NONE;
        if (n.parent >= 0) {
            const auto& sibs = nodes[static_cast<std::size_t>(n.parent)].kids;
            const auto at = std::find(sibs.begin(), sibs.end(), static_cast<int>(i));
            if (at + 1 != sibs.end()) {
                right = static_cast<std::uint32_t>(*(at + 1));
            }
        }
        le32(dir, NONE);
        le32(dir, right);
        le32(dir, n.kids.empty() ? NONE : static_cast<std::uint32_t>(n.kids.front()));
        dir.resize(dir.size() + 16 + 4 + 16, 0);  // clsid, state, times
        const std::uint64_t size = i == 0 ? mini_stream.size() : n.data != nullptr ? n.data->size() : 0;
        le32(dir, n.storage && i != 0 ? 0 : (size == 0 ? END : n.start));
        le64(dir, size);
    }
    dir.resize(dir_sectors * SECTOR, 0);
    out.insert(out.end(), dir.begin(), dir.end());
    Bytes mf;
    for (const std::uint32_t v : mini_fat) {
        le32(mf, v);
    }
    mf.resize(minifat_sectors * SECTOR, 0xFF);
    out.insert(out.end(), mf.begin(), mf.end());
    Bytes ms = mini_stream;
    ms.resize(ministream_sectors * SECTOR, 0);
    out.insert(out.end(), ms.begin(), ms.end());
    for (const Bytes* b : big) {
        Bytes padded = *b;
        padded.resize(sectors_for(b->size()) * SECTOR, 0);
        out.insert(out.end(), padded.begin(), padded.end());
    }
    return out;
}

Bytes outlook_msg(const MsgSpec& spec) {
    std::vector<std::pair<std::string, Bytes>> streams;
    const auto text_prop = [&](const std::string& prefix, std::uint16_t id, const std::string& value) {
        if (!value.empty()) {
            char name[40];
            std::snprintf(name, sizeof name, "__substg1.0_%04X001F", id);
            streams.emplace_back(prefix + name, utf16le(value));
        }
    };
    Bytes props(32, 0);  // the top-level header
    if (spec.filetime != 0) {
        le32(props, 0x00390040);  // PR_CLIENT_SUBMIT_TIME, PT_SYSTIME
        le32(props, 6);
        le64(props, spec.filetime);
    }
    streams.emplace_back("__properties_version1.0", props);
    text_prop("", 0x0037, spec.subject);
    text_prop("", 0x0C1A, spec.from_name);
    text_prop("", 0x5D01, spec.from_address);
    text_prop("", 0x0E04, spec.to);
    text_prop("", 0x0E03, spec.cc);
    text_prop("", 0x1000, spec.body);
    if (!spec.html.empty()) {
        streams.emplace_back("__substg1.0_10130102", Bytes(spec.html.begin(), spec.html.end()));
    }
    for (std::size_t i = 0; i < spec.attachments.size(); ++i) {
        char storage[48];
        std::snprintf(storage, sizeof storage, "__attach_version1.0_#%08zX/", i);
        Bytes aprops(8, 0);
        le32(aprops, 0x0E200003);  // PR_ATTACH_SIZE, PT_LONG
        le32(aprops, 6);
        le64(aprops, spec.attachments[i].second);
        streams.emplace_back(std::string(storage) + "__properties_version1.0", aprops);
        text_prop(storage, 0x3707, spec.attachments[i].first);
    }
    return compound_file(streams);
}

namespace {

std::uint32_t crc32(const Bytes& data) {
    std::uint32_t crc = 0xFFFFFFFFu;
    for (const std::uint8_t b : data) {
        crc ^= b;
        for (int k = 0; k < 8; ++k) {
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
        }
    }
    return ~crc;
}

std::string num(double v) {
    char buf[32];
    std::snprintf(buf, sizeof buf, "%g", v);
    std::string s = buf;
    for (char& c : s) {
        if (c == ',') {
            c = '.';  // whatever the C locale says
        }
    }
    return s;
}

/// A box's mesh as 3MF XML: 8 vertices, 12 triangles.
std::string box_mesh(const Box& b) {
    std::string m = "<mesh><vertices>";
    for (int i = 0; i < 8; ++i) {
        m += "<vertex x=\"" + num(i & 1 ? b.x : 0) + "\" y=\"" + num(i & 2 ? b.y : 0) + "\" z=\"" + num(i & 4 ? b.z : 0) +
             "\"/>";
    }
    m += "</vertices><triangles>";
    static const int faces[12][3] = {{0, 2, 1}, {1, 2, 3}, {4, 5, 6}, {5, 7, 6}, {0, 1, 4}, {1, 5, 4},
                                     {2, 6, 3}, {3, 6, 7}, {0, 4, 2}, {2, 4, 6}, {1, 3, 5}, {3, 7, 5}};
    for (const auto& f : faces) {
        m += "<triangle v1=\"" + std::to_string(f[0]) + "\" v2=\"" + std::to_string(f[1]) + "\" v3=\"" +
             std::to_string(f[2]) + "\"/>";
    }
    return m + "</triangles></mesh>";
}

}  // namespace

Bytes zip_store(const std::vector<std::pair<std::string, Bytes>>& entries) {
    Bytes out;
    Bytes central;
    for (const auto& [name, data] : entries) {
        const std::uint32_t offset = static_cast<std::uint32_t>(out.size());
        const std::uint32_t crc = crc32(data);
        const auto header = [&](Bytes& b, bool central_entry) {
            le32(b, central_entry ? 0x02014b50 : 0x04034b50);
            if (central_entry) {
                le16(b, 20);  // made by
            }
            le16(b, 20);  // needed
            le16(b, 0);   // flags
            le16(b, 0);   // stored
            le16(b, 0);   // time
            le16(b, 0x21);  // date 1980-01-01
            le32(b, crc);
            le32(b, static_cast<std::uint32_t>(data.size()));
            le32(b, static_cast<std::uint32_t>(data.size()));
            le16(b, static_cast<std::uint16_t>(name.size()));
            le16(b, 0);  // extra
            if (central_entry) {
                le16(b, 0);  // comment
                le16(b, 0);  // disk
                le16(b, 0);  // internal attributes
                le32(b, 0);  // external attributes
                le32(b, offset);
            }
            b.insert(b.end(), name.begin(), name.end());
        };
        header(out, false);
        out.insert(out.end(), data.begin(), data.end());
        header(central, true);
    }
    const std::uint32_t central_at = static_cast<std::uint32_t>(out.size());
    out.insert(out.end(), central.begin(), central.end());
    le32(out, 0x06054b50);
    le16(out, 0);
    le16(out, 0);
    le16(out, static_cast<std::uint16_t>(entries.size()));
    le16(out, static_cast<std::uint16_t>(entries.size()));
    le32(out, static_cast<std::uint32_t>(central.size()));
    le32(out, central_at);
    le16(out, 0);
    return out;
}

std::vector<std::pair<std::string, Bytes>> threemf_parts(const ThreeMfSpec& spec) {
    const std::string ns = "xmlns=\"http://schemas.microsoft.com/3dmanufacturing/core/2015/02\"";
    const std::string pns = " xmlns:p=\"http://schemas.microsoft.com/3dmanufacturing/production/2015/06\"";
    std::string model = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<model unit=\"" + spec.unit + "\" " + ns +
                        (spec.component_part.empty() ? "" : pns) + ">";
    if (!spec.title.empty()) {
        model += "<metadata name=\"Title\">" + spec.title + "</metadata>";
    }
    model += "<resources>";
    std::string objects_part = "<?xml version=\"1.0\"?>\n<model unit=\"" + spec.unit + "\" " + ns + "><resources>";
    std::string build = "<build>";
    for (std::size_t i = 0; i < spec.boxes.size(); ++i) {
        const Box& b = spec.boxes[i];
        const std::string id = std::to_string(i + 1);
        if (spec.component_part.empty()) {
            model += "<object id=\"" + id + "\" type=\"model\">" + box_mesh(b) + "</object>";
        } else {
            objects_part += "<object id=\"" + id + "\" type=\"model\">" + box_mesh(b) + "</object>";
            const std::string wrapper = std::to_string(100 + i);
            model += "<object id=\"" + wrapper + "\" type=\"model\"><components><component p:path=\"/" + spec.component_part +
                     "\" objectid=\"" + id + "\" transform=\"1 0 0 0 1 0 0 0 1 0 0 0\"/></components></object>";
        }
        const std::string target = spec.component_part.empty() ? id : std::to_string(100 + i);
        build += "<item objectid=\"" + target + "\" transform=\"1 0 0 0 1 0 0 0 1 " + num(b.at_x) + " " + num(b.at_y) +
                 " " + num(b.at_z) + "\"/>";
    }
    model += "</resources>" + build + "</build></model>";
    objects_part += "</resources><build/></model>";
    if (!spec.model_override.empty()) {
        model = spec.model_override;
    }
    std::vector<std::pair<std::string, Bytes>> parts;
    parts.emplace_back("[Content_Types].xml",
                       text("<?xml version=\"1.0\"?><Types xmlns=\"http://schemas.openxmlformats.org/package/2006/content-types\">"
                            "<Default Extension=\"model\" ContentType=\"application/vnd.ms-package.3dmanufacturing-3dmodel+xml\"/>"
                            "</Types>"));
    if (spec.with_rels) {
        parts.emplace_back("_rels/.rels",
                           text("<?xml version=\"1.0\"?><Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">"
                                "<Relationship Target=\"/3D/3dmodel.model\" Id=\"rel0\" "
                                "Type=\"http://schemas.microsoft.com/3dmanufacturing/2013/01/3dmodel\"/></Relationships>"));
    }
    parts.emplace_back("3D/3dmodel.model", text(model));
    if (!spec.component_part.empty()) {
        parts.emplace_back(spec.component_part, text(objects_part));
    }
    if (!spec.thumbnail.empty()) {
        parts.emplace_back("Metadata/thumbnail.png", spec.thumbnail);
    }
    return parts;
}

Bytes threemf(const ThreeMfSpec& spec) {
    return zip_store(threemf_parts(spec));
}

}  // namespace fileem::fixtures

