// The Java app's icons in the C++ app (ui/mdi): the name table, the embedded subset font, the glyphs drawn, their
// colours per theme, and every name that only comes from a table at run time.
#include <QAbstractItemModel>
#include <QApplication>
#include <QClipboard>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QFontDatabase>
#include <QFontMetrics>
#include <QImage>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMimeData>
#include <QTabWidget>
#include <QToolBar>
#include <QToolButton>
#include <QUrl>
#include <QPainter>
#include <QPixmap>
#include <catch2/catch_test_macros.hpp>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>

#include "core/file_types.h"
#include "core/places.h"
#include "core/session.h"
#include "core/view_mode.h"
#include "qt_app.h"
#include "temp_dir.h"
#include "ui/context_menu.h"
#include "ui/explorer_side.h"
#include "ui/file_tab.h"
#include "ui/file_table.h"
#include "ui/folder_tree.h"
#include "ui/base64_window.h"
#include "ui/main_window.h"
#include "ui/mdi.h"
#include "ui/menu_model.h"
#include "ui/tree_model.h"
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

TEST_CASE("the icon font never becomes a text font", "[icons][qt]") {
    testing::qt_app();
    ui::themes::apply(theme::Family::Classic, false);
    REQUIRE_FALSE(ui::mdi::icon_named("mdi2f-folder").pixmap(32).isNull());  // drawn at least once
    // in Qt's font database, a fallback could pick it for text (Windows CI: every letter of the text preview 0 wide)
    CHECK_FALSE(QFontDatabase::families().contains(QStringLiteral("fileEm MDI")));
    QLabel label(QStringLiteral("select"));
    CHECK(QFontMetrics(label.font()).horizontalAdvance(QStringLiteral("select")) > 0);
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
    // checked (a menu's current view, a toggle that is on): the accent, since menus draw no check mark beside an icon
    const QImage on = ui::mdi::icon("mdi2t-table").pixmap(QSize(24, 24), 1.0, QIcon::Normal, QIcon::On).toImage();
    CHECK(near(ink(on).strongest, QColor(QStringLiteral("#0969da"))));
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

// ---- the icons in the window ----

namespace {

bool wait_for(const std::function<bool()>& done, int timeout_ms = 10000) {
    QElapsedTimer t;
    t.start();
    while (!done()) {
        if (t.elapsed() > timeout_ms) {
            return false;
        }
        QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
    }
    return true;
}

struct Window {
    testing::TempDir tmp;
    std::unique_ptr<ui::MainWindow> window;

    Window() {
        testing::qt_app();
        ui::themes::apply(theme::Family::Classic, false);
        std::filesystem::create_directories(tmp.path() / "home" / "sub");
        std::filesystem::create_directories(tmp.path() / "config");
        std::ofstream(tmp.path() / "home" / "doc.pdf") << "x";
        qputenv("HOME", QByteArray::fromStdString((tmp.path() / "home").string()));
        qputenv("USERPROFILE", QByteArray::fromStdString((tmp.path() / "home").string()));
        qputenv("FILEEM_CONFIG_DIR", QByteArray::fromStdString((tmp.path() / "config").string()));
        qputenv("FILEEM_NO_LAUNCH", "1");
        window = std::make_unique<ui::MainWindow>(Session::load(tmp.path() / "config" / "session.properties"));
        window->show();
        REQUIRE(wait_for([&] { return !window->busy() && window->tab()->current_dir() == tmp.path() / "home"; }));
    }
    ~Window() { window.reset(); }
};

/// The Java literal an icon of ours stands for (GlyphEngine::iconName), empty for any other icon.
std::string name_of(const QIcon& icon) {
    return icon.name().toStdString();
}

/// Every item of a menu model, submenus included.
void flatten(const ui::menu::Items& items, std::vector<const ui::menu::Item*>& out) {
    for (const ui::menu::Item& i : items) {
        if (!i.separator) {
            out.push_back(&i);
            flatten(i.children, out);
        }
    }
}

}  // namespace

TEST_CASE("the toolbar has Java's icon buttons, in Java's order, with their text and tooltips", "[icons][ui]") {
    Window f;
    QToolBar* bar = f.window->toolbar();
    CHECK(bar->toolButtonStyle() == Qt::ToolButtonIconOnly);
    CHECK(bar->iconSize() == QSize(18, 18));
    const std::vector<std::pair<std::string, std::string>> java = {
        {"back", "mdi2a-arrow-left"},
        {"forward", "mdi2a-arrow-right"},
        {"up", "mdi2a-arrow-up"},
        {"refresh", "mdi2r-refresh"},
        {"newfolder", "mdi2f-folder-plus"},
        {"cut", "mdi2c-content-cut"},
        {"copy", "mdi2c-content-copy"},
        {"paste", "mdi2c-content-paste"},
        {"rename", "mdi2r-rename-box"},
        {"delete", "mdi2d-delete"},
        {"properties", "mdi2i-information-outline"},
        {"newtab", "mdi2t-tab-plus"},
        {"bookmark", "mdi2b-bookmark-outline"},
        {"view", "mdi2v-view-grid-outline"},
        {"preview", "mdi2f-file-eye-outline"},
        {"hidden", "mdi2e-eye"},
        {"dual", "mdi2v-view-split-vertical"},
        {"tools", "mdi2t-tools"},  // C++ only (2026-12-08): the Tools menu
        {"theme", "mdi2p-palette-outline"},
        {"mode", "mdi2t-theme-light-dark"},
        {"about", "mdi2i-information-variant"},
    };
    std::vector<std::string> order;
    for (QAction* a : bar->actions()) {
        if (!a->objectName().isEmpty()) {
            order.push_back(a->objectName().toStdString());
        }
    }
    std::vector<std::string> wanted;
    for (const auto& [name, icon] : java) {
        wanted.push_back(name);
    }
    CHECK(order == wanted);
    for (const auto& [name, icon] : java) {
        INFO(name);
        QAction* a = f.window->toolbar_action(QString::fromStdString(name));
        REQUIRE(a != nullptr);
        CHECK(name_of(a->icon()) == icon);
        CHECK(a->property("icon-id").toString().toStdString() == icon);
        CHECK_FALSE(a->text().isEmpty());     // the accessible name; tests find actions by it
        CHECK_FALSE(a->toolTip().isEmpty());  // what the icon does, as in Java
        CHECK(ink(a->icon(), 18).pixels > 0);
    }
}

// C++ only (asked for 2026-12-08): the toolbar's Tools menu opens the Base64 tool, a window of its own.
TEST_CASE("the Tools menu opens the Base64 tool, which encodes and decodes", "[icons][ui][base64]") {
    Window f;
    QAction* tools = f.window->toolbar_action(QStringLiteral("tools"));
    REQUIRE(tools != nullptr);
    auto* button = qobject_cast<QToolButton*>(f.window->toolbar()->widgetForAction(tools));
    REQUIRE(button != nullptr);
    CHECK(button->popupMode() == QToolButton::InstantPopup);
    QAction* item = f.window->tools_menu()->findChild<QAction*>(QStringLiteral("tools-base64"));
    REQUIRE(item != nullptr);
    CHECK(item->text() == QStringLiteral("Base64 encode / decode\u2026"));
    item->trigger();
    ui::Base64Window* tool = f.window->base64_window();
    REQUIRE(tool != nullptr);
    CHECK(tool->isVisible());
    CHECK(tool->parentWidget() == nullptr);  // parentless: dialogs on the main window don't block it
    CHECK_FALSE(tool->testAttribute(Qt::WA_QuitOnClose));
    item->trigger();
    CHECK(f.window->base64_window() == tool);  // one window, shown again

    tool->input()->setPlainText(QStringLiteral("héllo wörld"));
    tool->button(QStringLiteral("base64-encode"))->click();
    CHECK(tool->output()->toPlainText() == QStringLiteral("aMOpbGxvIHfDtnJsZA=="));
    CHECK(tool->status() == QStringLiteral("13 bytes encoded into 20 characters"));
    tool->button(QStringLiteral("base64-use"))->click();
    CHECK(tool->input()->toPlainText() == QStringLiteral("aMOpbGxvIHfDtnJsZA=="));
    tool->button(QStringLiteral("base64-decode"))->click();
    CHECK(tool->output()->toPlainText() == QStringLiteral("héllo wörld"));
    CHECK(tool->status() == QStringLiteral("13 bytes of text"));
    tool->button(QStringLiteral("base64-copy"))->click();
    CHECK(QApplication::clipboard()->text() == QStringLiteral("héllo wörld"));

    // URL-safe, bytes that aren't text, and what isn't Base64
    tool->input()->setPlainText(QStringLiteral("\u00fb\u00ff"));
    tool->url_safe()->setChecked(true);
    tool->button(QStringLiteral("base64-encode"))->click();
    CHECK(tool->output()->toPlainText() == QStringLiteral("w7vDvw"));
    tool->input()->setPlainText(QStringLiteral("AAEC/w=="));
    tool->button(QStringLiteral("base64-decode"))->click();
    CHECK(tool->output()->toPlainText() == QStringLiteral("00 01 02 FF"));
    CHECK(tool->status() == QStringLiteral("4 bytes, not text: shown as hex"));
    tool->input()->setPlainText(QStringLiteral("abc€d"));
    tool->button(QStringLiteral("base64-decode"))->click();
    CHECK(tool->output()->toPlainText().isEmpty());
    CHECK(tool->status() == QStringLiteral("This isn't Base64: \u201C€\u201D at character 4 can't be in it."));
    tool->input()->setPlainText(QStringLiteral("abcde"));
    tool->button(QStringLiteral("base64-decode"))->click();
    CHECK(tool->status().contains(QStringLiteral("length")));

    tool->button(QStringLiteral("base64-close"))->click();
    REQUIRE(wait_for([&] { return f.window->base64_window() == nullptr; }));  // deleted on close
}

TEST_CASE("the toolbar's bookmark button follows the folder, the file commands act on the selection", "[icons][ui]") {
    Window f;
    QAction* bookmark = f.window->toolbar_action(QStringLiteral("bookmark"));
    CHECK(bookmark->toolTip() == QStringLiteral("Bookmark this folder (Ctrl+D)"));
    bookmark->trigger();
    CHECK(f.window->bookmarks().contains(f.tmp.path() / "home"));
    CHECK(name_of(bookmark->icon()) == "mdi2b-bookmark");
    CHECK(bookmark->toolTip() == QStringLiteral("Remove bookmark (Ctrl+D)"));
    bookmark->trigger();
    CHECK_FALSE(f.window->bookmarks().contains(f.tmp.path() / "home"));
    CHECK(name_of(bookmark->icon()) == "mdi2b-bookmark-outline");

    f.window->tab()->table()->restore_selection({f.tmp.path() / "home" / "doc.pdf"}, true);
    QApplication::clipboard()->clear();
    f.window->toolbar_action(QStringLiteral("copy"))->trigger();
    const QMimeData* data = QApplication::clipboard()->mimeData();
    REQUIRE(data != nullptr);
    REQUIRE(data->hasUrls());
    CHECK(data->urls().front().toLocalFile().endsWith(QStringLiteral("doc.pdf")));
    f.window->toolbar_action(QStringLiteral("properties"))->trigger();
    CHECK(f.window->properties_windows().size() == 1);
}

TEST_CASE("the menus carry Java's icons", "[icons][ui]") {
    ui::menu::Environment env;
    env.can_paste = true;
    env.dual = true;
    std::vector<ui::menu::Items> menus = {
        ui::menu::file_menu({{"/x/a.zip", false}}, "/x", env),
        ui::menu::file_menu({{"/x/d", true}}, "/x", env),
        ui::menu::background_menu("/x", {}, env),
        ui::menu::search_result_menu(1, env),
        ui::menu::tree_menu({ui::menu::TreeKind::Folder, "/x/d"}, env),
        ui::menu::tree_menu({ui::menu::TreeKind::Bookmark, "/x/d", false, false, false, false}, env),
        ui::menu::tree_menu({ui::menu::TreeKind::Volume, "/media/u", true}, env),
        ui::menu::bookmarks_header_menu(),
        ui::menu::recent_header_menu(),
        ui::menu::recent_file_menu(),
    };
    env.bookmarked = true;
    menus.push_back(ui::menu::file_menu({{"/x/d", true}}, "/x", env));
    std::set<std::string> without;
    for (const auto& items : menus) {
        std::vector<const ui::menu::Item*> all;
        flatten(items, all);
        for (const ui::menu::Item* i : all) {
            INFO(i->label);
            if (i->icon.empty()) {
                without.insert(i->label);
            } else {
                CHECK(ui::mdi::find(i->icon));
            }
        }
    }
    // Java leaves these without an icon: the check items and the sort choices
    CHECK(without == std::set<std::string>{"Show hidden files", "Name", "Size", "Type", "Date modified", "Date created",
                                           "Extension", "Ascending", "Descending"});
    const auto icon_of = [](const ui::menu::Items& items, const char* label) {
        const ui::menu::Item* i = ui::menu::find(items, label);
        return i != nullptr ? i->icon : std::string("(none)");
    };
    CHECK(icon_of(menus[0], "Open") == "mdi2o-open-in-app");
    CHECK(icon_of(menus[4], "Open") == "mdi2f-folder-open-outline");  // the tree's Open is a folder
    CHECK(icon_of(menus[0], "Extract to folder") == "mdi2f-folder-zip-outline");
    CHECK(icon_of(menus[2], "View") == "mdi2v-view-grid-outline");
    CHECK(icon_of(menus[2], "View > Tiles") == "mdi2v-view-dashboard-outline");
    CHECK(icon_of(menus[2], "Sort by") == "mdi2s-sort");
    CHECK(icon_of(menus[2], "New > Text file") == "mdi2f-file-document-outline");
    CHECK(icon_of(menus[6], "Eject") == "mdi2e-eject");
    CHECK(icon_of(menus[1], "Add to bookmarks") == "mdi2b-bookmark-plus");
    CHECK(icon_of(menus.back(), "Remove from bookmarks") == "mdi2b-bookmark-remove");

    // rendered: the actions show them
    testing::qt_app();
    std::unique_ptr<QMenu> rendered(ui::render_menu(nullptr, menus[2], [](const std::string&) {}));
    QAction* copy_path = ui::find_action(rendered.get(), "Copy path");
    REQUIRE(copy_path != nullptr);
    CHECK(name_of(copy_path->icon()) == "mdi2c-clipboard-text-outline");
    QAction* tiles = ui::find_action(rendered.get(), "View > Tiles");
    REQUIRE(tiles != nullptr);
    CHECK(name_of(tiles->icon()) == "mdi2v-view-dashboard-outline");
    CHECK(ui::find_action(rendered.get(), "Show hidden files")->icon().isNull());
}

TEST_CASE("the tree, the list, the tab bar and the tab's buttons show Java's icons", "[icons][ui]") {
    Window f;
    ui::TreeModel& tree = f.window->left().tree().tree_model();
    const auto decoration = [&](const ui::TreeNode* n) {
        return name_of(tree.data(tree.index_of(n), Qt::DecorationRole).value<QIcon>());
    };
    CHECK(decoration(tree.quick_header()) == "mdi2s-star");
    CHECK(decoration(tree.volumes_header()) == "mdi2l-laptop");
    REQUIRE_FALSE(tree.quick_header()->children.empty());
    CHECK(decoration(tree.quick_header()->children[0].get()) == "mdi2h-home");
    for (const auto& v : tree.volumes_header()->children) {
        CHECK((decoration(v.get()) == "mdi2h-harddisk" || decoration(v.get()) == "mdi2u-usb-flash-drive" ||
               decoration(v.get()) == "mdi2s-server-network"));
    }
    f.window->bookmarks().add(f.tmp.path() / "home" / "sub");
    REQUIRE(tree.bookmarks_shown());
    CHECK(decoration(tree.bookmarks_header()) == "mdi2b-bookmark-multiple");
    CHECK(decoration(tree.bookmarks_header()->children[0].get()) == "mdi2b-bookmark");

    // the list: the file type's icon (no Qt style icon)
    QAbstractItemModel* list = f.window->tab()->table()->model();
    std::map<std::string, std::string> icons;
    for (int r = 0; r < list->rowCount(); ++r) {
        const QModelIndex i = list->index(r, 0);
        icons[i.data(Qt::DisplayRole).toString().toStdString()] = name_of(i.data(Qt::DecorationRole).value<QIcon>());
    }
    CHECK(icons["sub"] == "mdi2f-folder");
    CHECK(icons["doc.pdf"] == "mdi2f-file-pdf-box");

    // the tab: a folder; the new-tab button: a plus; the tab's bar
    auto* tabs = f.window->left().findChild<QTabWidget*>(QStringLiteral("tabs"));
    REQUIRE(tabs != nullptr);
    CHECK(name_of(tabs->tabIcon(0)) == "mdi2f-folder");
    auto* plus = f.window->left().findChild<QToolButton*>(QStringLiteral("new-tab"));
    REQUIRE(plus != nullptr);
    CHECK(name_of(plus->icon()) == "mdi2p-plus");
    CHECK(plus->text() == QStringLiteral("+"));
    auto* sort = f.window->tab()->findChild<QToolButton*>(QStringLiteral("sort-button"));
    REQUIRE(sort != nullptr);
    CHECK(name_of(sort->icon()) == "mdi2s-sort-ascending");
    auto* view = f.window->tab()->findChild<QToolButton*>(QStringLiteral("view-button"));
    REQUIRE(view != nullptr);
    CHECK(name_of(view->icon()) == "mdi2t-table");  // Details
    auto* filter = f.window->tab()->findChild<QLineEdit*>(QStringLiteral("filter-field"));
    REQUIRE(filter != nullptr);
    bool magnifier = false;
    for (QAction* a : filter->actions()) {
        magnifier = magnifier || name_of(a->icon()) == "mdi2m-magnify";
    }
    CHECK(magnifier);
}
