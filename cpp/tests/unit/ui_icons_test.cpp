// The Java app's icons in the C++ app (ui/mdi): the name table, the embedded subset font, the glyphs drawn, their
// colours per theme, and every name that only comes from a table at run time.
#include <QImage>
#include <QPainter>
#include <QPixmap>
#include <catch2/catch_test_macros.hpp>
#include <fstream>
#include <set>
#include <string>

#include "core/file_types.h"
#include "core/places.h"
#include "core/view_mode.h"
#include "qt_app.h"
#include "temp_dir.h"
#include "ui/mdi.h"
#include "ui/themes.h"

using namespace fileem;

namespace {

struct Ink {
    int pixels = 0;
    QRect box;
    QColor strongest;  // the most opaque pixel's colour
};

Ink ink(const QImage& image) {
    Ink r;
    int alpha = 0;
    const QImage img = image.convertToFormat(QImage::Format_ARGB32);
    for (int y = 0; y < img.height(); ++y) {
        for (int x = 0; x < img.width(); ++x) {
            const QColor c = img.pixelColor(x, y);
            if (c.alpha() > 0) {
                ++r.pixels;
                r.box |= QRect(x, y, 1, 1);
            }
            if (c.alpha() > alpha) {
                alpha = c.alpha();
                r.strongest = c;
            }
        }
    }
    return r;
}

Ink ink(const QIcon& icon, int px, QIcon::Mode mode = QIcon::Normal) {
    return ink(icon.pixmap(QSize(px, px), 1.0, mode).toImage());
}

bool near(const QColor& a, const QColor& b) {
    return std::abs(a.red() - b.red()) <= 2 && std::abs(a.green() - b.green()) <= 2 && std::abs(a.blue() - b.blue()) <= 2;
}

}  // namespace

TEST_CASE("the icon table is sorted, unique and is the list of names the script was given", "[icons]") {
    std::set<std::string> listed;
    std::ifstream in(FILEEM_REPO_ROOT "/cpp/src/ui/icons/mdi-names.txt");
    REQUIRE(in);
    for (std::string line; std::getline(in, line);) {
        line = line.substr(0, line.find('#'));
        while (!line.empty() && (line.back() == ' ' || line.back() == '\r')) {
            line.pop_back();
        }
        if (!line.empty()) {
            listed.insert(line);
        }
    }
    std::set<std::string> table;
    for (std::size_t i = 0; i < std::size(ui::mdi::kIcons); ++i) {
        if (i > 0) {
            CHECK(ui::mdi::kIcons[i - 1].name < ui::mdi::kIcons[i].name);
        }
        table.insert(std::string(ui::mdi::kIcons[i].name));
        CHECK(ui::mdi::kIcons[i].code >= 0xF0000);  // the font's private use plane
    }
    CHECK(listed == table);  // the table was regenerated after the list changed
    static_assert(ui::mdi::find("mdi2f-folder") == char32_t{0xF024B});
    static_assert(ui::mdi::find("mdi2a-arrow-left") == char32_t{0xF004D});
    static_assert(!ui::mdi::find("mdi2x-not-an-icon"));
    static_assert(ui::mdi::Name("mdi2f-folder").code() == 0xF024B);
}

TEST_CASE("every icon name that comes from a table at run time is in the font", "[icons]") {
    for (int c = 0; c <= static_cast<int>(file_types::Category::Link); ++c) {
        INFO(file_types::info(static_cast<file_types::Category>(c)).icon);
        CHECK(ui::mdi::find(file_types::info(static_cast<file_types::Category>(c)).icon));
    }
    for (view::Mode m : view::kAll) {
        INFO(view::info(m).icon);
        CHECK(ui::mdi::find(view::info(m).icon));
    }
    testing::TempDir home;
    for (const char* dir : {"Desktop", "Documents", "Downloads", "Pictures", "Music", "Videos"}) {
        std::filesystem::create_directory(home.path() / dir);
    }
    const auto quick = places::quick_access(home.path());
    CHECK(quick.size() > 1);
    for (const places::Place& p : quick) {
        INFO(p.icon);
        CHECK(ui::mdi::find(p.icon));
    }
    CHECK(ui::mdi::find("mdi2f-folder-move"));  // a linked folder (Icons.apply)
}

TEST_CASE("the subset font is embedded and every glyph draws inside its square", "[icons][qt]") {
    testing::qt_app();
    ui::themes::apply(theme::Family::Classic, false);
    CHECK(ui::mdi::family() == QStringLiteral("fileEm MDI"));
    for (const ui::mdi::Entry& e : ui::mdi::kIcons) {
        INFO(std::string(e.name));
        const QIcon icon = ui::mdi::icon_named(e.name);
        REQUIRE_FALSE(icon.isNull());
        const Ink drawn = ink(icon, 32);
        CHECK(drawn.pixels > 20);
        CHECK(std::max(drawn.box.width(), drawn.box.height()) >= 16);  // a glyph, not the tofu box or a dot
        CHECK(QRect(0, 0, 32, 32).contains(drawn.box));
    }
    // positive control: a code point the subset lacks draws nothing (no fallback font is merged in)
    CHECK(ui::mdi::icon_named("mdi2x-not-an-icon").isNull());
    CHECK(ink(ui::mdi::icon("mdi2f-folder"), 32, QIcon::Normal).pixels > 0);
    // centred in its square (the webfont's bearings are fixed by make-icon-font.py, its line box isn't the em box)
    const Ink folder = ink(ui::mdi::icon("mdi2f-folder"), 32);
    CHECK(std::abs(folder.box.center().x() - 15.5) <= 1.0);
    CHECK(std::abs(folder.box.center().y() - 15.5) <= 1.5);
    // high-DPI: twice the pixels
    const QPixmap hi = ui::mdi::icon("mdi2f-folder").pixmap(QSize(16, 16), 2.0);
    CHECK(hi.devicePixelRatio() == 2.0);
    CHECK(hi.width() == 32);
}

TEST_CASE("icons take their colour class's theme colour and follow theme changes", "[icons][qt]") {
    testing::qt_app();
    ui::themes::apply(theme::Family::Classic, false);
    const QIcon folder = ui::mdi::for_category(file_types::Category::Folder);
    CHECK(near(ink(folder, 24).strongest, QColor(QStringLiteral("#d9a02b"))));  // Java's app.css
    CHECK(near(ink(ui::mdi::icon("mdi2s-star", "icon-quick"), 24).strongest, QColor(QStringLiteral("#0969da"))));
    const QColor text = QApplication::palette().color(QPalette::Active, QPalette::ButtonText);
    CHECK(near(ink(ui::mdi::icon("mdi2a-arrow-left"), 24).strongest, text));
    const QColor disabled = QApplication::palette().color(QPalette::Disabled, QPalette::ButtonText);
    CHECK(near(ink(ui::mdi::icon("mdi2a-arrow-left"), 24, QIcon::Disabled).strongest, disabled));

    // the same QIcon is drawn in the new theme's colours: nothing has to set it again
    ui::themes::apply(theme::Family::Aurora, true);
    CHECK(near(ink(folder, 24).strongest, QColor(QStringLiteral("#fbbf24"))));
    CHECK(near(ink(ui::mdi::icon("mdi2a-arrow-left", "toolbar"), 24).strongest, QColor(QStringLiteral("#c7d2fe"))));
    CHECK(near(ink(ui::mdi::icon("mdi2l-laptop", "icon-header"), 24).strongest, QColor(QStringLiteral("#7f8db3"))));
    ui::themes::apply(theme::Family::Adwaita, false);
    CHECK(near(ink(folder, 24).strongest, QColor(QStringLiteral("#438de6"))));
    CHECK(near(ink(ui::mdi::for_category(file_types::Category::Image), 24).strongest, QColor(QStringLiteral("#3fa66a"))));
    ui::themes::apply(theme::Family::MacOs, true);
    CHECK(near(ink(ui::mdi::icon("mdi2h-harddisk", "icon-volume"), 24).strongest, QColor(QStringLiteral("#0a64d8"))));
    ui::themes::apply(theme::Family::Classic, true);
    CHECK(near(ink(ui::mdi::icon("mdi2f-file-document", "icon-text"), 24).strongest, QColor(QStringLiteral("#8b949e"))));
    // the delegates' pixmaps follow too
    CHECK(near(ink(ui::mdi::pixmap(file_types::Category::Pdf, false, 24, 1.0).toImage()).strongest,
               QColor(QStringLiteral("#d93a35"))));
    ui::themes::apply(theme::Family::Classic, false);
}
