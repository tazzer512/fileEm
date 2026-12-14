#pragma once
// Material Design Icons (the font ikonli wraps), by ikonli's names ("mdi2f-folder"). The glyphs
// the app uses are a subset font embedded as a resource (src/ui/icons, made by cpp/tools/make-icon-font.py from the
// names in mdi-names.txt). An icon is drawn when it is painted, in the colour the current theme gives its colour class
// (`icon-folder`, `icon-quick`, ... classes; none = the text colour), so a theme change recolours every icon
// without setting it again.
//
// A name written in the code is checked while compiling (`Name` is consteval); names that come from tables at run
// time (file types, view modes, places) go through `icon_named`, and a unit test checks every one of them.

#include <QColor>
#include <QIcon>
#include <QPixmap>
#include <QString>
#include <optional>
#include <string_view>

#include "core/file_types.h"

namespace fileem::ui::mdi {

struct Entry {
    std::string_view name;
    char32_t code;
};

/// Every icon of the subset font, sorted by name.
inline constexpr Entry kIcons[] = {
#include "ui/icons/mdi_table.inc"
};

/// The code point of an icon name, if the font has it.
constexpr std::optional<char32_t> find(std::string_view name) {
    std::size_t lo = 0;
    std::size_t hi = std::size(kIcons);
    while (lo < hi) {
        const std::size_t mid = (lo + hi) / 2;
        if (kIcons[mid].name < name) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    if (lo < std::size(kIcons) && kIcons[lo].name == name) {
        return kIcons[lo].code;
    }
    return std::nullopt;
}

namespace detail {
// not constexpr: reaching it while compiling a Name is the error "not in the icon font"
inline char32_t icon_not_in_the_font(std::string_view) {
    return 0;
}
}  // namespace detail

/// An icon name checked at compile time: `mdi::icon("mdi2f-folder")` builds only when the font has the icon (add new
/// names to src/ui/icons/mdi-names.txt and run cpp/tools/make-icon-font.py).
class Name {
public:
    consteval Name(const char* name) : name_(name), code_(lookup(name_)) {}  // NOLINT: implicit on purpose
    constexpr std::string_view name() const { return name_; }
    constexpr char32_t code() const { return code_; }

private:
    static consteval char32_t lookup(std::string_view name) {
        const auto code = find(name);
        return code ? *code : detail::icon_not_in_the_font(name);
    }
    std::string_view name_;
    char32_t code_;
};

/// The usual size of an icon in a menu, a tree row or the tab's bar; the toolbar's are 18.
inline constexpr int kSize = 16;
inline constexpr int kToolbarSize = 18;

/// An icon in the colour of `style_class` (colour classes: "icon-folder", "icon-quick", ...; empty is the
/// text colour, "toolbar" the toolbar's). Disabled icons are drawn in the disabled text colour, selected ones (Qt's
/// Selected mode) in the selection's text colour when they use the text colour, checked ones (QIcon::On: the current
/// view in a menu, a toolbar toggle that is on) in the accent colour.
QIcon icon(Name name, std::string_view style_class = {});
/// A toolbar icon: icon(name, "toolbar"), except that the macOS theme draws it from the system's icon theme (WhiteSur
/// first: core/toolbar_icons, ui/system_icons) in the same colours when the theme has it. Its QIcon::name() is then the
/// system icon's ("go-previous-symbolic"), else the glyph's.
QIcon toolbar_icon(Name name);
/// The same for a name known only at run time; a null icon for a name the font lacks (tests check all of them).
QIcon icon_named(std::string_view name, std::string_view style_class = {});

/// A file type's icon (a linked folder is "mdi2f-folder-move"), in its type's colour.
QIcon for_category(file_types::Category category, bool linked_folder = false);
/// The same as a pixmap of `px` logical pixels at `dpr` (delegates that draw it themselves); cached.
QPixmap pixmap(file_types::Category category, bool linked_folder, int px, qreal dpr);

/// The colour the current theme gives a colour class, in an icon mode.
QColor color(std::string_view style_class, QIcon::Mode mode = QIcon::Normal);

/// The icon's name as the "icon-id" property of the widget showing it (tests tell the icons apart by it).
inline QString id(Name name) {
    return QString::fromLatin1(name.name().data(), static_cast<qsizetype>(name.name().size()));
}

/// The icon font's family ("fileEm MDI"); empty when the resource is missing. The font is never added to Qt's font
/// database, so text never falls back to it.
QString family();

}  // namespace fileem::ui::mdi
