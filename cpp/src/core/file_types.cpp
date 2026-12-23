#include "core/file_types.h"

#include <sstream>
#include <string>
#include <unordered_map>
#include <unordered_set>

#include "core/text.h"

namespace fileem::file_types {

const CategoryInfo& info(Category c) {
    static const CategoryInfo table[] = {
        {"mdi2f-folder", "icon-folder", "Folder"},         {"mdi2f-file-outline", "icon-file", "File"},
        {"mdi2f-file-image", "icon-image", "Image"},       {"mdi2f-file-music", "icon-audio", "Audio"},
        {"mdi2f-file-video", "icon-video", "Video"},       {"mdi2z-zip-box", "icon-archive", "Archive"},
        {"mdi2f-file-pdf-box", "icon-pdf", "Document"},    {"mdi2f-file-word", "icon-word", "Document"},
        {"mdi2f-file-excel", "icon-excel", "Spreadsheet"}, {"mdi2f-file-powerpoint", "icon-ppt", "Presentation"},
        {"mdi2f-file-code", "icon-code", "Source File"},   {"mdi2f-file-document", "icon-text", "Text Document"},
        {"mdi2a-application", "icon-exe", "Application"},  {"mdi2f-file-link", "icon-file", "Shortcut"},
    };
    return table[static_cast<int>(c)];
}

const char* id(Category c) {
    static const char* const ids[] = {"folder", "file",        "image",        "audio", "video", "archive",    "pdf",
                                      "word",   "spreadsheet", "presentation", "code",  "text",  "executable", "link"};
    return ids[static_cast<int>(c)];
}

namespace {

/// The tracker formats libopenmpt plays (each one is in its list of extensions, tracker_test checks, but OctaMED's
/// mmd0..mmd3, which it knows by their content), less those whose extension means something else more often (stp:
/// STEP drawings, mus, fmt, ...).
constexpr const char* kModules =
    "mod m15 stk nst wow s3m xm it mptm mo3 med mmd0 mmd1 mmd2 mmd3 okt 669 amf ams dbm digi dmf dsm dsym far gdm "
    "imf mdl mt2 mtm psm ptm stm stx ult umx symmod";

const std::unordered_map<std::string, Category>& by_extension() {
    static const std::unordered_map<std::string, Category> map = [] {
        std::unordered_map<std::string, Category> m;
        const auto reg = [&m](Category c, const char* exts) {
            std::istringstream in(exts);
            std::string e;
            while (in >> e) {
                m[e] = c;
            }
        };
        reg(Category::Image,
            "jpg jpeg png gif bmp webp svg tif tiff ico tga heic heif raw cr2 cr3 nef nrw arw srf sr2 dng pef orf "
            "rw2 raf srw erf kdc dcr 3fr mef mos iiq rwl psd xcf avif jp2 j2k j2c jpc jpf jpx ppm pgm pbm pnm");
        reg(Category::Audio, "mp3 wav flac ogg oga m4a aac wma opus mid midi aiff");
        reg(Category::Audio, kModules);  // played as modules
        reg(Category::Audio, "sid psid rsid");  // C64 tunes
        reg(Category::Video, "mp4 mkv avi mov wmv webm m4v mpg mpeg flv 3gp ts");
        reg(Category::Archive, "zip rar 7z tar gz tgz bz2 xz zst lz lzma cab iso jar war");
        reg(Category::Pdf, "pdf");
        reg(Category::Word, "doc docx odt rtf pages");
        reg(Category::Spreadsheet, "xls xlsx ods csv tsv numbers");
        reg(Category::Presentation, "ppt pptx odp key");
        reg(Category::Code,
            "java kt kts scala groovy py js mjs ts tsx jsx c h cpp hpp cc cs go rs rb php swift "
            "html htm css scss less xml json yaml yml toml sh bash zsh fish bat cmd ps1 sql gradle properties "
            "lua pl r dart vue fxml aspx ascx asax ashx asmx asp master cshtml vbhtml razor jsp vb");
        reg(Category::Text, "txt md markdown log ini cfg conf nfo readme");
        reg(Category::Executable, "exe msi app dmg deb rpm appimage apk bin run com pkg snap flatpak");
        reg(Category::Link, "lnk url desktop webloc");
        return m;
    }();
    return map;
}

}  // namespace

std::string extension(std::string_view name, bool directory) {
    if (directory) {
        return "";
    }
    const auto dot = name.rfind('.');
    if (dot == std::string_view::npos || dot == 0 || dot + 1 >= name.size()) {
        return "";
    }
    return text::to_lower(name.substr(dot + 1));
}

Category category(std::string_view ext, bool directory) {
    if (directory) {
        return Category::Folder;
    }
    const auto& map = by_extension();
    const auto it = map.find(std::string(ext));
    return it == map.end() ? Category::File : it->second;
}

std::string description(std::string_view ext, Category cat) {
    if (cat == Category::Folder) {
        return "Folder";
    }
    if (ext.empty()) {
        return "File";
    }
    const std::string upper = text::to_upper(ext);
    return cat == Category::File ? upper + " File" : upper + " " + info(cat).label;
}

bool is_module(std::string_view ext) {
    static const std::unordered_set<std::string> set = [] {
        std::unordered_set<std::string> m;
        std::istringstream in(kModules);
        std::string e;
        while (in >> e) {
            m.insert(e);
        }
        return m;
    }();
    return set.count(std::string(ext)) != 0;
}

std::vector<std::string> module_extensions() {
    std::vector<std::string> out;
    std::istringstream in(kModules);
    std::string e;
    while (in >> e) {
        out.push_back(e);
    }
    return out;
}

bool is_sid(std::string_view ext) {
    return ext == "sid" || ext == "psid" || ext == "rsid";
}

std::string module_prefix(std::string_view name) {
    const auto dot = name.find('.');
    if (dot == std::string_view::npos || dot + 1 >= name.size()) {
        return "";
    }
    const std::string prefix = text::to_lower(name.substr(0, dot));
    return prefix == "mod" || prefix == "med" || prefix == "okt" ? prefix : "";
}

}  // namespace fileem::file_types
