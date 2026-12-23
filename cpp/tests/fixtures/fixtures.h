#pragma once
// Small image files for tests and fuzz seeds (RAW fixtures and a small PSD
// writer): TIFF structures (CR2, NEF, RW2 ...), CR3 boxes, RAF headers, Photoshop
// documents, Netpbm files, pictures with lying headers. No Qt; real JPEGs come from fixtures_qt.h.
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace fileem::fixtures {

using Bytes = std::vector<std::uint8_t>;

Bytes text(const std::string& s);

/// A WAV file (16-bit PCM): `seconds` of a sine at `hz` (0: silence) at half of full scale, the same in every channel,
/// with RIFF INFO tags (id, value: "INAM" title, "IART" artist, "IPRD" album, "ICRD" date, "IGNR" genre).
Bytes wav(int rate, int channels, double seconds, double hz,
          const std::vector<std::pair<std::string, std::string>>& tags = {});
/// A 4-channel ProTracker module ("M.K.") named `title`: one looping sample (a square wave, 259 Hz at C-2) and one
/// pattern that plays it on the first channel from the first row, ended after `rows` rows (1..64) by a pattern break.
Bytes protracker_mod(const std::string& title, int rows);
/// An OctaMED module (MMD0) of the same kind: 4 tracks, one block of `lines` lines (1..256) playing one looping square
/// wave sample on the first track.
Bytes octamed_mmd0(int lines);
/// A Commodore 64 SID tune (PSID v2, PAL, MOS 6581) with `songs` songs (1..256): a 6502 init routine at $1000 sets
/// the SID's first voice to a held pulse wave, 255 Hz in song 1 and 511 Hz in the others; the play routine does
/// nothing. Its title, author and release line as given (at most 31 characters, Latin-1).
Bytes psid(const std::string& title, const std::string& author, const std::string& released, int songs);
Bytes concat(const Bytes& a, const Bytes& b);

/// A valid PNG whose header promises w x h pixels but holds only a few bytes of image data: a
/// decoder that trusts the header would allocate gigabytes for it.
Bytes png_claiming(std::uint32_t w, std::uint32_t h);

/// An OLE compound file (version 3, 512-byte sectors) holding `streams`, named by path ("storage/stream"; storages
/// are made for the folders). Streams under 4096 bytes go in the mini stream, like real files.
Bytes compound_file(const std::vector<std::pair<std::string, Bytes>>& streams);

/// An Outlook .msg with these properties (Unicode strings), a client submit time (FILETIME) and attachments
/// (name, size). An empty `html` writes no HTML body; an empty `body` no plain one.
struct MsgSpec {
    std::string subject, from_name, from_address, to, cc, body, html;
    std::uint64_t filetime = 0;
    std::vector<std::pair<std::string, std::uint32_t>> attachments;
};
Bytes outlook_msg(const MsgSpec& spec);

/// A ZIP file holding `entries` (name, bytes) stored without compression.
Bytes zip_store(const std::vector<std::pair<std::string, Bytes>>& entries);

/// The model XML of a 3MF part: boxes (an object each: size x, y, z), placed by build items at their offsets.
/// With `component_part` set, the boxes' meshes go into that part and the start part's objects only refer to them
/// (Bambu Studio / PrusaSlicer files); `parts` then gets that part's XML.
struct Box {
    double x = 10, y = 10, z = 10;
    double at_x = 0, at_y = 0, at_z = 0;
};
struct ThreeMfSpec {
    std::vector<Box> boxes{Box{}};
    std::string unit = "millimeter";
    std::string title;
    std::string component_part;  // e.g. "3D/Objects/object_1.model"
    Bytes thumbnail;             // Metadata/thumbnail.png when not empty
    bool with_rels = true;       // _rels/.rels naming the start part
    std::string model_override;  // when not empty: the start part's XML as given
};
Bytes threemf(const ThreeMfSpec& spec);
/// The parts of `threemf(spec)` by name, for readers that take parts directly.
std::vector<std::pair<std::string, Bytes>> threemf_parts(const ThreeMfSpec& spec);

/// A valid PDF of `pages` pages (US Letter, each with its number as text), with `title` in its information.
Bytes pdf(int pages, const std::string& title = "Fixture");
/// The same PDF with a comment of `padding` zero bytes after its header (offsets moved along), as the parts around the
/// comment: write `head`, then `padding` zeros (a hole: seek past them), then `tail`. For files of any size.
struct PaddedPdf {
    Bytes head;
    Bytes tail;
};
PaddedPdf pdf_padded(int pages, std::uint64_t padding, const std::string& title = "Fixture");
/// A BMP header promising w x h 24-bit pixels, followed by almost none.
Bytes bmp_claiming(std::int32_t w, std::int32_t h);
/// The start of a lossless JPEG (SOF3), like the raw sensor data in CR2/DNG: not viewable.
Bytes lossless_jpeg(std::uint16_t w, std::uint16_t h);
/// Just enough JPEG (SOI, SOF0, EOI) for readers that only look at the frame header; no decoder
/// can show it. Fuzz seeds use it so they need no encoder.
Bytes fake_jpeg(std::uint16_t w, std::uint16_t h);
/// The same JPEG with an EXIF block (APP1) holding an orientation.
Bytes with_exif_orientation(const Bytes& jpeg, std::uint16_t orientation);

/// One TIFF IFD for tiff(); values that need it are laid out after the IFDs.
class Ifd {
public:
    Ifd& short_value(std::uint16_t tag, std::uint16_t v);
    Ifd& long_value(std::uint16_t tag, std::uint32_t v);
    /// `data` somewhere in the file: its offset under `offset_tag`, its length under `length_tag`.
    Ifd& data(std::uint16_t offset_tag, std::uint16_t length_tag, const Bytes& data);
    /// An UNDEFINED value (bytes stored at an offset), like RW2's JpgFromRaw.
    Ifd& undefined(std::uint16_t tag, const Bytes& data);
    /// A sub-IFD: the IFD at `index` in the list given to tiff().
    Ifd& sub_ifd(std::size_t index);
    /// The IFD after this one: the one at `index`.
    Ifd& next(std::size_t index);

private:
    friend Bytes tiff(bool, std::uint16_t, const std::vector<Ifd>&);
    struct Entry {
        std::uint16_t tag, type;
        std::uint32_t count;
        enum Kind { Number, Data, Sub } kind;
        std::uint32_t number = 0;
        Bytes blob;
        std::size_t index = 0;
    };
    std::vector<Entry> entries_;
    std::optional<std::size_t> next_;
};

/// A TIFF file: the header (`magic`: 42, or 0x55 for RW2), then `ifds` (the first is IFD0), then
/// their data. Big-endian ("MM", as Nikon) or little-endian ("II").
Bytes tiff(bool big_endian, std::uint16_t magic, const std::vector<Ifd>& ifds);

/// A CR2-like file: a full-size JPEG in IFD0's strip (with the orientation), a thumbnail in IFD1,
/// lossless raw data in IFD2.
Bytes cr2(const Bytes& preview, const Bytes& thumbnail, std::uint16_t orientation);
/// A Fujifilm RAF: its header points to the JPEG.
Bytes raf(const Bytes& jpeg);
/// A Canon CR3: ftyp, moov with Canon's uuid box (CMT1 = TIFF with the orientation), the PRVW box.
Bytes cr3(const Bytes& jpeg, std::uint16_t orientation);

/// PackBits with both runs (3+ equal bytes) and literals, to exercise both decoder branches.
Bytes pack_bits(const Bytes& row);

/// A Photoshop document's parts for psd().
struct Psd {
    std::uint16_t version = 1;  ///< 1: PSD, 2: PSB
    std::uint16_t mode = 3;     ///< 0 bitmap, 1 grey, 2 indexed, 3 RGB, 4 CMYK, 9 Lab
    std::uint16_t depth = 8;
    std::uint32_t width = 1;
    std::uint32_t height = 1;
    std::vector<Bytes> planes;      ///< channel planes, planes[c][y * row_bytes + x]
    std::uint16_t compression = 0;  ///< 0 raw, 1 RLE, 2 ZIP (written as junk)
    Bytes color_data;
    Bytes resources;
};
/// A minimal Photoshop file: header, color data, resources, no layers, the composite image.
Bytes psd(const Psd& d);
/// One plane of w x h with the value f(x, y).
Bytes plane(std::uint32_t w, std::uint32_t h, const std::function<int(int, int)>& f);
/// Image resource 1036 holding `jpeg` as a 16 x 8 thumbnail.
Bytes psd_jpeg_thumbnail(const Bytes& jpeg);

/// A Netpbm file: the text header, then the pixel bytes.
Bytes netpbm(const std::string& header, const Bytes& pixels = {});

// ---- pictures (pictures.cpp) ----
/// A GIF of w x h: a frame of one colour (0xRRGGBB) for each of `colours`, shown `hundredths` of a second each; it starts
/// over `again` times (0: always, -1: it doesn't say, so it plays once).
Bytes gif(int w, int h, const std::vector<std::uint32_t>& colours, int hundredths, int again = 0);
/// A Targa picture of one colour (0xRRGGBB): its lower half black, stored from the bottom up, plain or run-length packed.
Bytes tga(int w, int h, std::uint32_t colour, bool packed);
/// An icon file that holds the given PNG pictures (their sizes are `sides`).
Bytes ico(const std::vector<std::pair<int, Bytes>>& pngs);

}  // namespace fileem::fixtures
