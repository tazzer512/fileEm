#pragma once
// Maps file extensions to a category (icon, style class, description).

#include <string>
#include <string_view>
#include <vector>

namespace fileem::file_types {

enum class Category {
    Folder,
    File,
    Image,
    Audio,
    Video,
    Archive,
    Pdf,
    Word,
    Spreadsheet,
    Presentation,
    Code,
    Text,
    Executable,
    Link,
};

struct CategoryInfo {
    const char* icon;         // Material Design Icons name, e.g. "mdi2f-folder"
    const char* style_class;  // colour class of the icon, e.g. "icon-folder"
    const char* label;        // "Image", "Source File", ...
};

const CategoryInfo& info(Category c);
/// The lower-case id of a category: "folder", "image", "pdf", "code" ...
const char* id(Category c);

/// The lower-cased text after the last dot; empty for folders, dot files ("<.bashrc>"), a trailing
/// dot and names without a dot.
std::string extension(std::string_view name, bool directory);

Category category(std::string_view extension, bool directory);

/// "Folder", "File", "XYZ File", "PNG Image".
std::string description(std::string_view extension, Category category);

/// True for the extensions of tracker modules ("mod", "med", "xm", "s3m", "it" ...; lower case), which are Audio and
/// which the preview plays through libopenmpt (C++ only).
bool is_module(std::string_view extension);
/// All of those extensions.
std::vector<std::string> module_extensions();

/// True for Commodore 64 SID tunes ("sid", "psid", "rsid"), which are Audio and which the preview plays through
/// libsidplayfp (C++ only).
bool is_sid(std::string_view extension);

/// The format an Amiga-style name gives by its prefix ("MOD.Klisje", "med.song", "okt.tune": "mod", "med", "okt"),
/// or "": on the Amiga a module's type came first. Only those three, and only with a name after the dot.
std::string module_prefix(std::string_view name);

}  // namespace fileem::file_types
