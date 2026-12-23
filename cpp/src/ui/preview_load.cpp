// Loading files for the preview (see preview_load.h).
#include "ui/preview_load.h"

#include <QByteArray>
#include <algorithm>
#include <atomic>
#include <cerrno>
#include <charconv>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include "core/archive_tree.h"
#include "core/docx.h"
#include "core/file_types.h"
#include "core/formats.h"
#include "core/fs_util.h"
#include "core/iwork.h"
#include "core/java_decompiler.h"
#include "core/model3mf.h"
#include "core/office_docs.h"
#include "core/os.h"
#include "core/outlook_msg.h"
#include "core/preview_lines.h"
#include "core/preview_zoom.h"
#include "core/syntax.h"
#include "core/text.h"
#include "core/x509.h"
#include "img/decode.h"
#include "img/info.h"
#include "img/sid.h"
#include "img/tracker.h"
#include "ops/archive_formats.h"
#include "ops/archive_listing.h"
#include "ops/zip_entries.h"
#include "ui/dialogs.h"
#include "core/image_extensions.h"
#include "img/animation.h"
#include "img/qt_decoder.h"

namespace fileem::ui::preview_load {

namespace fs = std::filesystem;
namespace pv = fileem::preview_view;

namespace {

std::atomic<std::uint64_t> g_free_memory{0};  // 0: what the system says

/// The compiled class `bytes` as Java source: `text`, or `why_not` says what is wrong with it. `sibling` reads another
/// class file next to it.
std::optional<std::string> java_source(std::span<const std::uint8_t> bytes, const std::string& name,
                                       std::function<std::optional<std::vector<std::uint8_t>>(const std::string&)> sibling,
                                       const std::stop_token& stop, std::string& why_not) {
    java::Options options;
    options.file_name = name;
    options.sibling = std::move(sibling);
    options.stop = [stop] { return stop.stop_requested(); };
    std::string why;
    if (auto source = java::decompile(bytes, options, why)) {
        return std::move(source->text);
    }
    why_not = "This compiled Java class can't be read: " + why + ".";
    return std::nullopt;
}

/// A PDF or an Outlook message is read whole, whatever its size, as long as it fits in the memory that is free: what
/// reads it needs up to twice as much on top, and without the memory the whole computer comes to a stop.
std::size_t whole_document_limit() {
    const std::uint64_t set = g_free_memory.load();
    const auto free = set != 0 ? std::optional(set) : os::available_memory();
    return free ? static_cast<std::size_t>(*free / 3) : std::numeric_limits<std::size_t>::max();
}

std::string no_memory_for(const std::string& what) {
    return what + " is too big to preview with the memory that is free now.";
}

/// A tracker module, read and parsed here, never on the UI thread; the player renders it on a thread of its own.
void load_module(const Request& r, const std::stop_token& stop, Loaded& out) {
    const fs::path& path = r.entry.path();
    const auto file = read_whole(path, tracker::MAX_MODULE_BYTES, stop);
    if (!file) {
        out.why_not = "the file is too big for a module";
    } else {
        const auto bytes = std::span(reinterpret_cast<const std::uint8_t*>(file->constData()),
                                     static_cast<std::size_t>(file->size()));
        out.module = tracker::Module::load(bytes, out.why_not);
    }
}

/// A SID tune, like a module: the C64 is emulated on the player's own thread.
void load_sid(const Request& r, const std::stop_token& stop, Loaded& out) {
    const fs::path& path = r.entry.path();
    const auto file = read_whole(path, sid::MAX_SID_BYTES, stop);
    if (!file) {
        out.why_not = "the file is too big for a SID tune";
    } else {
        const auto bytes = std::span(reinterpret_cast<const std::uint8_t*>(file->constData()),
                                     static_cast<std::size_t>(file->size()));
        out.tune = sid::Tune::load(bytes, out.why_not);
    }
}

/// The most of a certificate file that is read to decode it; a bigger one shows as text.
constexpr std::size_t kMaxCertificateBytes = 8u * 1024 * 1024;

/// A certificate's details, its text (PEM) a click away; what holds none shows as text.
void load_certificate(const Request& r, const std::stop_token& stop, Loaded& out) {
    const fs::path& path = r.entry.path();
    const preview::ViewAs view = r.view;
    if (const auto file = read_whole(path, kMaxCertificateBytes, stop)) {
        const auto bytes = std::span(reinterpret_cast<const std::uint8_t*>(file->constData()),
                                     static_cast<std::size_t>(file->size()));
        if (const auto decoded = x509::decode_file(bytes)) {
            const std::int64_t now = std::chrono::duration_cast<std::chrono::seconds>(
                                         std::chrono::system_clock::now().time_since_epoch())
                                         .count();
            out.html = x509::to_html(*decoded, now);
            out.certificate = true;
            out.text = preview::Text{preview::looks_binary(bytes) ? x509::to_text(*decoded, now)
                                                                  : preview::decode(bytes, false),
                                     false};
            return;
        }
    }
    if (view == preview::ViewAs::Certificate) {
        out.why_not = "There is no certificate in this file.";
    } else {
        out.text = preview::read_text(path, preview::MAX_TEXT_BYTES);
    }
}

/// A compiled class as Java; a file that only has the name (or the choice) of a class shows as what it is.
void load_java(const Request& r, const std::stop_token& stop, Loaded& out) {
    const fs::path& path = r.entry.path();
    const FileEntry& e = r.entry;
    const preview::ViewAs view = r.view;
    const auto file = read_whole(path, java::MAX_CLASS_BYTES, stop);
    const auto bytes = file ? std::span(reinterpret_cast<const std::uint8_t*>(file->constData()),
                                        static_cast<std::size_t>(file->size()))
                            : std::span<const std::uint8_t>();
    if (!java::looks_like_class(bytes)) {
        if (view == preview::ViewAs::Java) {
            out.why_not = "This is not a compiled Java class.";
        } else {
            out.text = preview::read_text(path, preview::MAX_TEXT_BYTES);
        }
        return;
    }
    const fs::path folder = path.parent_path();
    const auto sibling = [folder, stop](const std::string& name) -> std::optional<std::vector<std::uint8_t>> {
        constexpr std::size_t kMostOfSibling = 1024 * 1024;
        const fs::path other = folder / fs_util::from_utf8(name);
        std::error_code ec;
        if (!fs::is_regular_file(other, ec)) {
            return std::nullopt;
        }
        const auto data = read_whole(other, kMostOfSibling, stop);
        if (!data) {
            return std::nullopt;
        }
        return std::vector<std::uint8_t>(data->begin(), data->end());
    };
    if (auto source = java_source(bytes, e.name(), sibling, stop, out.why_not)) {
        out.text = preview::Text{std::move(*source), false};
        out.java = true;
    }
}

/// A Pages or Numbers document: its text and tables, else the pages or the picture it carries of itself; else `why_not`.
void load_iwork(const fs::path& path, bool numbers, const std::stop_token& stop, Loaded& out) {
    const auto parts = ops::zip_entries::read_all(path, iwork::wanted, iwork::MAX_PART_BYTES, iwork::MAX_ALL_BYTES, stop);
    if (stop.stop_requested()) {
        return;
    }
    auto result = iwork::read(parts.value_or(iwork::Parts()), numbers);
    if (result.document) {
        out.text = preview::Text{std::move(result.document->text), result.document->truncated};
        out.html = std::move(result.document->html);
        return;
    }
    if (!result.pdf.empty()) {
        out.pdf = QByteArray(reinterpret_cast<const char*>(result.pdf.data()), static_cast<qsizetype>(result.pdf.size()));
        return;
    }
    if (!result.picture.empty()) {
        if (const QImage image = img::picture_of(result.picture, kOwnPictureSide); !image.isNull()) {
            out.image = image;
            out.info.summary = "The file's own preview picture";
            return;
        }
        result.why_not = "There is nothing in it that can be shown.";
    }
    out.why_not = std::string("Cannot show this ") + (numbers ? "spreadsheet. " : "document. ") + result.why_not;
}

/// A Word, PowerPoint or Excel document.
void load_office(const Request& r, const std::stop_token&, Loaded& out) {
    const fs::path& path = r.entry.path();
    const FileEntry& e = r.entry;
    const docx::ReadPart read_part = [&path](const std::string& name) {
        return ops::zip_entries::read(path, name, docx::MAX_PART_BYTES);
    };
    const std::string ext = e.extension();
    auto doc = office_docs::is_pptx(ext)   ? office_docs::read_pptx(read_part)
               : office_docs::is_xlsx(ext) ? office_docs::read_xlsx(read_part)
                                           : docx::read(read_part);
    if (doc) {
        out.text = preview::Text{std::move(doc->text), doc->truncated};
        out.html = std::move(doc->html);
    }
}

/// An Outlook message as text.
void load_mail(const Request& r, const std::stop_token& stop, Loaded& out) {
    const fs::path& path = r.entry.path();
    const auto file = read_whole(path, whole_document_limit(), stop);
    if (!file) {
        out.why_not = no_memory_for("This Outlook message");
    } else {
        const auto bytes = std::span(reinterpret_cast<const std::uint8_t*>(file->constData()),
                                     static_cast<std::size_t>(file->size()));
        if (const auto message = outlook_msg::read(bytes)) {
            out.text = preview::Text{outlook_msg::to_text(*message), false};
        }
    }
}

/// A PDF's bytes: PDFium reads them from memory.
void load_pdf(const Request& r, const std::stop_token& stop, Loaded& out) {
    const fs::path& path = r.entry.path();
    auto file = read_whole(path, whole_document_limit(), stop);  // PDFium reads it from memory
    if (!file) {
        out.why_not = no_memory_for("This PDF");
    } else {
        out.pdf = std::move(*file);
    }
}

/// The start of the file, for its EXIF (empty when it can't be read: the information just has less in it).
std::vector<std::uint8_t> head_of(const fs::path& path) {
    std::vector<std::uint8_t> head(img::info::HEAD_BYTES);
    std::ifstream in(path, std::ios::binary);
    in.read(reinterpret_cast<char*>(head.data()), static_cast<std::streamsize>(head.size()));
    head.resize(in ? head.size() : static_cast<std::size_t>(std::max<std::streamsize>(0, in.gcount())));
    return head;
}

/// A picture, at most `r.side` pixels wide and high, and what is known about it.
void load_picture(const Request& r, const std::stop_token& stop, Loaded& out) {
    const fs::path& path = r.entry.path();
    const FileEntry& e = r.entry;
    const auto decoded = img::decode(path, r.side, stop);
    if (decoded && decoded->width > 0 && decoded->height > 0) {
        const QImage view(decoded->rgba.data(), decoded->width, decoded->height, decoded->width * 4,
                          QImage::Format_RGBA8888);
        out.image = view.convertToFormat(QImage::Format_ARGB32_Premultiplied);
        out.info = img::info::describe(e, decoded->full_width, decoded->full_height, head_of(path));
        const std::string ext = e.extension();
        if ((ext == "gif" || ext == "webp") && img::max_file_size(img::Format::Common) >= static_cast<std::uint64_t>(e.size())) {
            const auto bytes = read_whole(path, static_cast<std::size_t>(img::max_file_size(img::Format::Common)), stop);
            if (bytes && img::Animation::moves(*bytes)) {
                out.moving = *bytes;
            }
        }
    } else if (image_ext::is_drawing(e.extension())) {
        out.text = preview::read_text(path, preview::MAX_TEXT_BYTES);  // it can't be drawn: its text
    }
}

}  // namespace

void set_free_memory_for_tests(std::uint64_t bytes) {
    g_free_memory.store(bytes);
}

/// A whole file, up to `limit` bytes; nullopt when it is bigger. Throws when it can't be read.
std::optional<QByteArray> read_whole(const fs::path& path, std::size_t limit, const std::stop_token& stop) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        throw std::runtime_error(std::error_code(errno, std::generic_category()).message());
    }
    QByteArray data;
    in.seekg(0, std::ios::end);
    if (const auto size = static_cast<std::streamoff>(in.tellg()); size > 0) {
        if (static_cast<std::uint64_t>(size) > limit) {
            return std::nullopt;  // known before reading any of it
        }
        // grown in one step: a big file isn't copied over and over (a file that grows meanwhile still reads whole)
        data.reserve(static_cast<qsizetype>(size));
    }
    in.clear();
    in.seekg(0, std::ios::beg);
    char chunk[1 << 16];
    while (in && !stop.stop_requested()) {
        in.read(chunk, sizeof chunk);
        const auto got = in.gcount();
        if (got <= 0) {
            break;
        }
        if (static_cast<std::size_t>(data.size()) + static_cast<std::size_t>(got) > limit) {
            return std::nullopt;
        }
        data.append(chunk, static_cast<qsizetype>(got));
    }
    if (in.bad()) {
        throw std::runtime_error("read error");
    }
    return data;
}

/// What a document is called in messages: "A Word document", "A PowerPoint presentation", "A Pages document", ...
std::string office_name(const std::string& extension) {
    return office_docs::is_pptx(extension)   ? "A PowerPoint presentation"
           : office_docs::is_xlsx(extension) ? "An Excel workbook"
           : iwork::is_pages(extension)      ? "A Pages document"
           : iwork::is_numbers(extension)    ? "A Numbers spreadsheet"
                                             : "A Word document";
}

bool is_picture(preview::Kind kind) {
    return kind == preview::Kind::Image || kind == preview::Kind::Psd || kind == preview::Kind::Raw ||
           kind == preview::Kind::ImageIo;
}

preview::Kind kind_for(const FileEntry& e, preview::ViewAs view) {
    preview::Kind kind = preview::kind_of(e.extension(), e.is_directory());
    if (!e.is_directory() && ops::archive_listing::listable(e.name())) {
        kind = preview::Kind::Archive;  // its folders and files
    }
    if (!e.is_directory() && x509::is_certificate_file(e.extension())) {
        kind = preview::Kind::Certificate;  // decoded when it holds a certificate
    }
    if (kind == preview::Kind::Other && !e.is_directory() && !file_types::module_prefix(e.name()).empty()) {
        kind = preview::Kind::Module;  // an Amiga-style name: "MOD.Klisje"
    }
    if (view != preview::ViewAs::Auto && kind != preview::Kind::Folder) {
        kind = view == preview::ViewAs::Java          ? preview::Kind::JavaClass
               : view == preview::ViewAs::Certificate ? preview::Kind::Certificate
                                                      : preview::Kind::Text;
    }
    return kind;
}

Loaded load(const Request& r, const std::stop_token& stop) {
    using preview::Kind;
    using preview::ViewAs;
    Loaded out;
    const fs::path& path = r.entry.path();
    // text and raw were asked for whatever the file is; Java and Certificate have a kind of their own
    if (r.kind == Kind::Text && r.view == ViewAs::Raw) {
        out.text = preview::read_raw(path);
        return out;
    }
    if (r.kind == Kind::Text && r.view != ViewAs::Auto) {
        out.text = preview::read_text(path, preview::MAX_TEXT_BYTES, true);
        return out;
    }
    switch (r.kind) {
        case Kind::Video:
        case Kind::Audio:
            break;  // the player opens and decodes the file on its own threads
        case Kind::Module:
            load_module(r, stop, out);
            break;
        case Kind::Sid:
            load_sid(r, stop, out);
            break;
        case Kind::Certificate:
            load_certificate(r, stop, out);
            break;
        case Kind::JavaClass:
            load_java(r, stop, out);
            break;
        case Kind::Archive: {
            const auto listing = ops::archive_listing::list(path, ops::archive_listing::MAX_ENTRIES, stop);
            out.text = preview::Text{archive_tree::to_text(listing), false};
            out.archive = std::make_shared<const archive_tree::Tree>(archive_tree::build(listing));
            break;
        }
        case Kind::Model3d:
            load_model(r, stop, out);
            break;
        case Kind::Office:
            if (const std::string ext = r.entry.extension(); iwork::is_pages(ext) || iwork::is_numbers(ext)) {
                load_iwork(path, iwork::is_numbers(ext), stop, out);
            } else {
                load_office(r, stop, out);
            }
            break;
        case Kind::Mail:
            load_mail(r, stop, out);
            break;
        case Kind::Pdf:
            load_pdf(r, stop, out);
            break;
        case Kind::Image:
        case Kind::Psd:
        case Kind::Raw:
        case Kind::ImageIo:
            load_picture(r, stop, out);
            break;
        case Kind::Text:
        case Kind::Folder:
        case Kind::Other:
            out.text = preview::read_text(path, preview::MAX_TEXT_BYTES);
            break;
    }
    return out;
}

EntryLoaded load_entry(const fs::path& archive, const std::string& entry, std::span<const std::uint8_t> data,
                       preview::ViewAs view, const std::stop_token& stop) {
    EntryLoaded out;
    const auto last = entry.find_last_of('/');
    const std::string name = last == std::string::npos ? entry : entry.substr(last + 1);
    const std::string extension = file_types::extension(name, false);
    if (view == preview::ViewAs::Raw) {
        const bool part = data.size() > preview::MAX_RAW_BYTES;
        out.text = preview::hex_dump(data.first(std::min(data.size(), preview::MAX_RAW_BYTES))) +
                   (part ? pv::truncated_note() : std::string());
        return out;
    }
    const bool automatic = view == preview::ViewAs::Auto;
    if (automatic && preview::kind_of(extension, false) == preview::Kind::Image) {
        if (const QImage image = img::picture_of(data, kEntryPictureSide); !image.isNull()) {
            out.image = image;
            return out;
        }
    }
    if (automatic && java::is_class_file(extension) && java::looks_like_class(data)) {
        // the other classes it may need are read from the same folder of the archive
        const auto slash = entry.rfind('/');
        const std::string folder = slash == std::string::npos ? std::string() : entry.substr(0, slash + 1);
        const auto sibling = [archive, folder, stop](const std::string& other) -> std::optional<std::vector<std::uint8_t>> {
            try {
                return ops::archive_listing::read_entry(archive, folder + other, kMaxEntryBytes, stop);
            } catch (const std::runtime_error&) {
                return std::nullopt;  // not in the archive
            }
        };
        if (auto source = java_source(data, name, sibling, stop, out.message)) {
            out.text = std::move(*source);
        } else {
            out.message = name + "\n" + out.message;
            out.offer = true;
        }
        return out;
    }
    if (automatic && x509::is_certificate_file(extension)) {
        if (const auto decoded = x509::decode_file(data)) {
            out.text = x509::to_text(*decoded, std::chrono::duration_cast<std::chrono::seconds>(
                                                   std::chrono::system_clock::now().time_since_epoch())
                                                   .count());
            return out;
        }
    }
    const bool cut = data.size() > preview::MAX_TEXT_BYTES;
    const auto read = preview::text_of(data.first(std::min(data.size(), preview::MAX_TEXT_BYTES)), cut, !automatic);
    if (!read) {
        out.message = name + "\n" + formats::size(static_cast<std::int64_t>(data.size())) +
                      " · no preview for this kind of file.";
        out.offer = true;
        return out;
    }
    std::string text = read->content;
    if (cut) {
        text += pv::truncated_note();
    }
    out.text = std::move(text);
    return out;
}

}  // namespace fileem::ui::preview_load
