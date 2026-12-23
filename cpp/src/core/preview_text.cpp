#include "core/preview_text.h"

#include "core/docx.h"
#include "core/office_docs.h"

#include <algorithm>
#include <fstream>
#include <set>
#include <stdexcept>
#include <system_error>
#include <utility>
#include <vector>

#include "core/file_types.h"
#include "core/fs_util.h"
#include "core/image_extensions.h"
#include "core/iwork.h"
#include "core/java_decompiler.h"
#include "core/mesh_files.h"
#include "core/text.h"

namespace fileem::preview {

namespace {

const std::set<std::string_view>& text_extensions() {
    static const std::set<std::string_view> set = {
        "txt",  "text", "md",  "markdown", "log",        "csv",       "tsv",        "json",     "xml",   "yaml", "yml",
        "toml", "ini",  "cfg", "conf",     "properties", "env",       "html",       "htm",      "css",   "js",   "mjs",
        "ts",   "tsx",  "jsx", "java",     "kt",         "kts",       "groovy",     "gradle",   "scala", "py",   "rb",
        "go",   "rs",   "c",   "h",        "cpp",        "hpp",       "cc",         "cs",       "swift", "m",    "php",
        "pl",   "lua",  "sh",  "bash",     "zsh",        "fish",      "bat",        "cmd",      "ps1",   "sql",  "r",
        "tex",  "srt",  "vtt", "diff",     "patch",      "gitignore", "dockerfile", "makefile",
        // ASP.NET and classic ASP
        "aspx", "ascx", "asax", "ashx", "asmx", "master", "cshtml", "vbhtml", "razor", "asp", "jsp", "vb"};
    return set;
}

bool valid_utf8(std::string_view s) {
    std::size_t pos = 0;
    while (pos < s.size()) {
        if (text::next(s, pos) >= text::kRawByteBase) {
            return false;
        }
    }
    return true;
}

}  // namespace

Kind kind_of(std::string_view e, bool directory) {
    if (directory)
        return Kind::Folder;
    if (image_ext::is_common(e) || image_ext::is_tga(e))
        return Kind::Image;
    if (image_ext::is_psd(e))
        return Kind::Psd;
    if (image_ext::is_raw(e))
        return Kind::Raw;
    if (image_ext::is_jpeg2000(e) || image_ext::is_netpbm(e))
        return Kind::ImageIo;
    if (file_types::category(e, false) == file_types::Category::Video)
        return Kind::Video;  // played by the pane
    if (file_types::is_module(e))
        return Kind::Module;
    if (file_types::is_sid(e))
        return Kind::Sid;  // a C64 tune, played through libsidplayfp
    if (file_types::category(e, false) == file_types::Category::Audio && e != "mid" && e != "midi")
        return Kind::Audio;  // played by the pane, with a visualiser
    if (e == "pdf")
        return Kind::Pdf;  // pages drawn by Qt Pdf
    if (e == "msg")
        return Kind::Mail;  // an Outlook message, shown as text
    if (e == "3mf" || mesh_files::is_stl(e) || mesh_files::is_obj(e))
        return Kind::Model3d;  // a 3D model, drawn shaded
    if (java::is_class_file(e))
        return Kind::JavaClass;  // decompiled
    if (docx::is_docx(e) || office_docs::is_pptx(e) || office_docs::is_xlsx(e) || iwork::is_pages(e) ||
        iwork::is_numbers(e))
        return Kind::Office;  // a Word, PowerPoint, Excel, Pages or Numbers document, shown as rich text
    return text_extensions().count(e) != 0 ? Kind::Text : Kind::Other;
}

bool looks_binary(std::span<const std::uint8_t> data) {
    const std::size_t n = std::min<std::size_t>(data.size(), 8192);
    std::size_t control = 0;
    for (std::size_t i = 0; i < n; ++i) {
        const std::uint8_t b = data[i];
        if (b == 0) {
            return true;
        }
        if (b < 32 && b != '\t' && b != '\n' && b != '\r' && b != '\f' && b != 27) {
            ++control;
        }
    }
    return n > 0 && control * 20 > n;
}

namespace {

/// decode, also saying how many bytes of `data` the text holds and whether it fell back to Latin-1.
std::string decode_counted(std::span<const std::uint8_t> data, bool truncated, std::size_t& used, bool& latin1) {
    const std::size_t start =
        data.size() >= 3 && data[0] == 0xef && data[1] == 0xbb && data[2] == 0xbf ? 3 : 0;  // byte order mark
    std::size_t end = data.size();
    if (truncated) {
        // don't let a multi-byte character split by the read limit spoil the whole decode
        std::size_t back = 0;
        while (back < 3 && end >= back + 1 + start && (data[end - back - 1] & 0xc0) == 0x80) {
            ++back;
        }
        if (end >= back + 1 + start && (data[end - back - 1] & 0xc0) == 0xc0) {
            end = end - back - 1;
        }
    }
    const std::string_view utf8(reinterpret_cast<const char*>(data.data()) + start, end - start);
    if (valid_utf8(utf8)) {
        used = end;
        latin1 = false;
        return std::string(utf8);
    }
    std::string out;  // Latin-1: every byte is the code point of the same value
    for (std::size_t i = start; i < data.size(); ++i) {
        text::append(out, data[i]);
    }
    used = data.size();
    latin1 = true;
    return out;
}

}  // namespace

std::string decode(std::span<const std::uint8_t> data, bool truncated) {
    std::size_t used = 0;
    bool latin1 = false;
    return decode_counted(data, truncated, used, latin1);
}

namespace {

/// Which UTF-16 the bytes are: 'l' (little endian), 'b', or 0. Without a byte order mark: English text in UTF-16 has a
/// 0 in every other byte and nowhere else.
char utf16_kind(std::span<const std::uint8_t> data) {
    if (data.size() >= 2 && data[0] == 0xff && data[1] == 0xfe) {
        return 'l';
    }
    if (data.size() >= 2 && data[0] == 0xfe && data[1] == 0xff) {
        return 'b';
    }
    const std::size_t n = std::min<std::size_t>(data.size(), 8192) & ~std::size_t{1};
    std::size_t zeros[2] = {0, 0};
    for (std::size_t i = 0; i < n; ++i) {
        zeros[i % 2] += data[i] == 0 ? 1 : 0;
    }
    if (n < 8) {
        return 0;
    }
    if (zeros[0] == 0 && zeros[1] * 10 >= n / 2 * 7) {
        return 'l';
    }
    return zeros[1] == 0 && zeros[0] * 10 >= n / 2 * 7 ? 'b' : char{0};
}

std::string from_utf16(std::span<const std::uint8_t> data, bool big) {
    const auto unit = [&](std::size_t i) {
        return static_cast<char32_t>(big ? data[i] << 8 | data[i + 1] : data[i + 1] << 8 | data[i]);
    };
    std::string out;
    out.reserve(data.size() / 2);
    std::size_t i = data.size() >= 2 && unit(0) == 0xFEFF ? 2 : 0;
    for (; i + 1 < data.size(); i += 2) {
        char32_t c = unit(i);
        if (c >= 0xD800 && c < 0xDC00 && i + 3 < data.size() && unit(i + 2) >= 0xDC00 && unit(i + 2) < 0xE000) {
            c = 0x10000 + ((c - 0xD800) << 10) + (unit(i + 2) - 0xDC00);
            i += 2;
        } else if (c >= 0xD800 && c < 0xE000) {
            c = 0xFFFD;
        }
        text::append(out, c == 0 ? U'\uFFFD' : c);
    }
    return out;
}

/// Binary data as text: what isn't a character (or is a control one) is a dot.
std::string printable(std::span<const std::uint8_t> data) {
    const std::string_view s(reinterpret_cast<const char*>(data.data()), data.size());
    std::string out;
    out.reserve(s.size() * 2);
    for (std::size_t pos = 0; pos < s.size();) {
        const char32_t c = text::next(s, pos);
        const bool control = (c < 32 && c != '\t' && c != '\n' && c != '\r') || (c >= 0x7f && c < 0xa0);
        text::append(out, control || c >= text::kRawByteBase ? U'\u00B7' : c);
    }
    return out;
}

/// At most `max_bytes` from the start of a regular file (nullopt: it isn't one) and whether there is more.
std::optional<std::pair<std::vector<std::uint8_t>, bool>> read_start(const std::filesystem::path& file,
                                                                     std::size_t max_bytes) {
    std::error_code ec;
    if (!std::filesystem::is_regular_file(file, ec)) {
        return std::nullopt;
    }
    std::ifstream in(file, std::ios::binary);
    if (!in) {
        throw std::runtime_error("cannot read " + fs_util::to_utf8(file));
    }
    std::vector<std::uint8_t> data(max_bytes);
    in.read(reinterpret_cast<char*>(data.data()), static_cast<std::streamsize>(max_bytes));
    data.resize(static_cast<std::size_t>(in.gcount()));
    const bool truncated = data.size() == max_bytes && in.peek() != std::ifstream::traits_type::eof();
    return std::pair(std::move(data), truncated);
}

}  // namespace

std::optional<Text> text_of(std::span<const std::uint8_t> data, bool truncated, bool force) {
    Text t;
    t.truncated = truncated;
    if (const char kind = utf16_kind(data); kind != 0) {
        t.content = from_utf16(data, kind == 'b');
        t.utf16 = true;
        t.next = data.size();
        return t;
    }
    if (looks_binary(data)) {
        if (!force) {
            return std::nullopt;
        }
        t.content = printable(data);
        t.binary = true;
        t.next = data.size();
        return t;
    }
    std::size_t used = 0;
    t.content = decode_counted(data, truncated, used, t.latin1);
    if (truncated && !t.content.empty() && t.content.back() == '\r') {
        // a "\r\n" cut in two would read as two line ends once the rest follows
        t.content.pop_back();
        --used;
    }
    t.next = used;
    return t;
}

std::optional<Text> read_text(const std::filesystem::path& file, std::size_t max_bytes, bool force) {
    const auto start = read_start(file, max_bytes);
    return start ? text_of(start->first, start->second, force) : std::nullopt;
}

std::string hex_dump(std::span<const std::uint8_t> data) {
    static const char* const digits = "0123456789abcdef";
    constexpr std::size_t kRow = 16;
    std::string out;
    out.reserve((data.size() / kRow + 1) * 80);
    for (std::size_t at = 0; at < data.size(); at += kRow) {
        for (int shift = 28; shift >= 0; shift -= 4) {
            out += digits[(at >> shift) & 15];
        }
        out += "  ";
        const std::size_t n = std::min(kRow, data.size() - at);
        for (std::size_t i = 0; i < kRow; ++i) {
            if (i < n) {
                out += digits[data[at + i] >> 4];
                out += digits[data[at + i] & 15];
            } else {
                out += "  ";
            }
            out += i == 7 ? "  " : " ";
        }
        out += ' ';
        for (std::size_t i = 0; i < n; ++i) {
            const std::uint8_t b = data[at + i];
            out += b >= 32 && b < 127 ? static_cast<char>(b) : '.';
        }
        out += '\n';
    }
    return out;
}

std::optional<Text> read_raw(const std::filesystem::path& file, std::size_t max_bytes) {
    const auto start = read_start(file, max_bytes);
    if (!start) {
        return std::nullopt;
    }
    Text t;
    t.content = hex_dump(start->first);
    t.truncated = start->second;
    t.binary = true;
    return t;
}

const char* view_name(ViewAs view) {
    switch (view) {
        case ViewAs::Auto: return "Automatic";
        case ViewAs::Text: return "Plain text";
        case ViewAs::Raw: return "Raw (hexadecimal)";
        case ViewAs::Java: return "Decompiled Java";
        case ViewAs::Certificate: return "Certificate";
        case ViewAs::Markdown: return "Markdown";
        case ViewAs::Log: return "Log file";
        case ViewAs::Json: return "JSON";
        case ViewAs::Xml: return "XML";
        case ViewAs::Yaml: return "YAML";
        case ViewAs::Properties: return "Properties";
    }
    return "";
}

std::string assumed_name(ViewAs view, const std::string& name) {
    switch (view) {
        case ViewAs::Auto: return name;
        case ViewAs::Java: return "x.java";
        case ViewAs::Markdown: return "x.md";
        case ViewAs::Log: return "x.log";
        case ViewAs::Json: return "x.json";
        case ViewAs::Xml: return "x.xml";
        case ViewAs::Yaml: return "x.yaml";
        case ViewAs::Properties: return "x.properties";
        default: return "x";
    }
}

TextPiece read_more(const std::filesystem::path& file, std::uint64_t offset, std::size_t max_bytes, bool latin1) {
    std::ifstream in(file, std::ios::binary);
    if (!in) {
        throw std::runtime_error("cannot read " + fs_util::to_utf8(file));
    }
    in.seekg(static_cast<std::streamoff>(offset));
    std::vector<std::uint8_t> data(max_bytes);
    if (in) {
        in.read(reinterpret_cast<char*>(data.data()), static_cast<std::streamsize>(max_bytes));
    }
    data.resize(static_cast<std::size_t>(std::max<std::streamsize>(in.gcount(), 0)));
    in.clear();
    TextPiece piece;
    piece.end = data.size() < max_bytes || in.peek() == std::ifstream::traits_type::eof();
    std::size_t used = data.size();
    if (!piece.end) {
        const auto newline = std::find(data.rbegin(), data.rend(), std::uint8_t{'\n'});
        if (newline != data.rend()) {
            used = static_cast<std::size_t>(data.rend() - newline);  // just after it
        } else if (!latin1) {
            // one long line: don't split a character
            std::size_t back = 0;
            while (back < 3 && back < used && (data[used - back - 1] & 0xc0) == 0x80) {
                ++back;
            }
            if (back < used && (data[used - back - 1] & 0xc0) == 0xc0) {
                used -= back + 1;
            }
            if (used > 0 && data[used - 1] == '\r') {
                --used;
            }
        } else if (used > 0 && data[used - 1] == '\r') {
            --used;
        }
        if (used == 0) {
            used = data.size();  // nothing to hold back: go on regardless
        }
    }
    piece.next = offset + used;
    const std::string_view bytes(reinterpret_cast<const char*>(data.data()), used);
    piece.content.reserve(used);
    if (latin1) {
        for (const char c : bytes) {
            text::append(piece.content, static_cast<unsigned char>(c));
        }
    } else {
        std::size_t pos = 0;
        while (pos < bytes.size()) {
            const char32_t cp = text::next(bytes, pos);
            if (cp >= text::kRawByteBase) {
                text::append(piece.content, U'\uFFFD');
                piece.lossy = true;
            } else {
                text::append(piece.content, cp);
            }
        }
    }
    return piece;
}

bool is_markdown(std::string_view extension) {
    return extension == "md" || extension == "markdown" || extension == "mdown" || extension == "mkd" ||
           extension == "mkdn";
}

}  // namespace fileem::preview
