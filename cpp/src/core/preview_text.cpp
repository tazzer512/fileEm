#include "core/preview_text.h"

#include "core/docx.h"

#include <algorithm>
#include <fstream>
#include <set>
#include <stdexcept>
#include <system_error>

#include "core/file_types.h"
#include "core/fs_util.h"
#include "core/image_extensions.h"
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
        "tex",  "srt",  "vtt", "diff",     "patch",      "gitignore", "dockerfile", "makefile", "svg"};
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
    if (image_ext::is_common(e))
        return Kind::Image;
    if (image_ext::is_psd(e))
        return Kind::Psd;
    if (image_ext::is_raw(e))
        return Kind::Raw;
    if (image_ext::is_jpeg2000(e) || image_ext::is_netpbm(e))
        return Kind::ImageIo;
    if (file_types::category(e, false) == file_types::Category::Video)
        return Kind::Video;  // played by the pane (C++ only)
    if (e == "pdf")
        return Kind::Pdf;  // pages drawn by Qt Pdf (C++ only)
    if (e == "msg")
        return Kind::Mail;  // an Outlook message, shown as text (C++ only)
    if (e == "3mf")
        return Kind::Model3d;  // a 3D printing model, drawn shaded (C++ only)
    if (docx::is_docx(e))
        return Kind::Word;  // a Word document, shown as rich text (C++ only)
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

std::string decode(std::span<const std::uint8_t> data, bool truncated) {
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
        return std::string(utf8);
    }
    std::string out;  // Latin-1: every byte is the code point of the same value
    for (std::size_t i = start; i < data.size(); ++i) {
        text::append(out, data[i]);
    }
    return out;
}

std::optional<Text> read_text(const std::filesystem::path& file, std::size_t max_bytes) {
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
    if (looks_binary(data)) {
        return std::nullopt;
    }
    return Text{decode(data, truncated), truncated};
}

bool is_markdown(std::string_view extension) {
    return extension == "md" || extension == "markdown" || extension == "mdown" || extension == "mkd" ||
           extension == "mkdn";
}

}  // namespace fileem::preview
