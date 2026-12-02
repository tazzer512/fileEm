#include "fixtures.h"

#include <algorithm>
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

Bytes pdf(int pages, const std::string& title) {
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
    std::string out = "%PDF-1.4\n";
    std::vector<std::size_t> offsets;
    for (std::size_t i = 0; i < objects.size(); ++i) {
        offsets.push_back(out.size());
        out += std::to_string(i + 1) + " 0 obj\n" + objects[i] + "\nendobj\n";
    }
    const std::size_t xref = out.size();
    out += "xref\n0 " + std::to_string(objects.size() + 1) + "\n0000000000 65535 f \n";
    for (const std::size_t o : offsets) {
        char line[24];
        std::snprintf(line, sizeof line, "%010zu 00000 n \n", o);
        out += line;
    }
    out += "trailer\n<< /Size " + std::to_string(objects.size() + 1) + " /Root 1 0 R /Info 4 0 R >>\nstartxref\n" +
           std::to_string(xref) + "\n%%EOF\n";
    return Bytes(out.begin(), out.end());
}

}  // namespace fileem::fixtures
