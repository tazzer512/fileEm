// The macOS theme's look outside fileEm's own widgets: the Wayland title bar (ui/mac_titlebar, drawn by the decoration
// plugin ui/wayland_decoration) and the toolbar's icons from the system's icon theme (core/toolbar_icons,
// ui/system_icons, ui/mdi toolbar_icon). The plugin itself needs a Wayland compositor; here its layout and drawing,
// the theme's switch and the plugin's registration are checked on the offscreen platform.
#include <QAction>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QIcon>
#include <QImage>
#include <QJsonArray>
#include <QJsonObject>
#include <QPainter>
#include <QPluginLoader>
#include <QToolBar>
#include <catch2/catch_test_macros.hpp>
#include <functional>
#include <string>

#include "core/session.h"
#include "core/toolbar_icons.h"
#include "qt_app.h"
#include "temp_dir.h"
#include "ui/app_setup.h"
#include "ui/mac_titlebar.h"
#include "ui/main_window.h"
#include "ui/mdi.h"
#include "ui/system_icons.h"
#include "ui/themes.h"

using namespace fileem;
using fileem::testing::TempDir;
namespace fs = std::filesystem;
namespace mt = fileem::ui::mac_titlebar;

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

mt::Look light_look() {
    mt::Look l;
    l.title = QStringLiteral("Documents");
    l.font = QGuiApplication::font();
    l.background = QColor(0xf6, 0xf6, 0xf6);
    l.text = QColor(0x26, 0x26, 0x26);
    l.border = QColor(0xdc, 0xdc, 0xdc);
    return l;
}

/// A title bar drawn on a transparent surface: frame (10, 10, 400, 100), bar 39 high, 10 px of shadow.
QImage draw(const mt::Look& look) {
    QImage image(420, 120, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    QPainter p(&image);
    mt::paint(p, QRectF(10, 10, 400, 100), 39, 10, look);
    return image;
}

QColor at(const QImage& image, QPointF pos) {
    return image.pixelColor(pos.toPoint());
}

/// An icon theme in `root`: index.theme listing `dirs`, and `icons` (name -> folder) as SVGs of a filled square.
void make_theme(const fs::path& root, const std::string& name, const std::string& dirs,
                const std::vector<std::pair<std::string, std::string>>& icons) {
    fs::create_directories(root / name);
    testing::write_file(root / name / "index.theme",
                        "[Icon Theme]\nName=" + name + "\nDirectories=" + dirs + "\n");
    for (const auto& [icon, dir] : icons) {
        fs::create_directories(root / name / dir);
        testing::write_file(root / name / dir / (icon + ".svg"),
                            "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"16\" height=\"16\">"
                            "<rect x=\"2\" y=\"2\" width=\"12\" height=\"12\" fill=\"#363636\"/></svg>");
    }
}

/// Icon themes only from a temp folder while it lives (the user's real ones never count in a test).
struct IconThemes {
    TempDir tmp;
    QStringList paths_before = QIcon::themeSearchPaths();
    QString theme_before = QIcon::themeName();
    IconThemes() {
        testing::qt_app();
        QIcon::setThemeSearchPaths({QString::fromStdString(tmp.path().string())});
        ui::system_icons::clear_cache();
    }
    ~IconThemes() {
        QIcon::setThemeSearchPaths(paths_before);
        QIcon::setThemeName(theme_before);
        ui::system_icons::clear_cache();
        ui::themes::apply(theme::Family::Classic, false);
    }
};

}  // namespace

TEST_CASE("the traffic lights: three 12 px circles on the left of the bar, each with a little room around", "[titlebar]") {
    const QRectF bar(10, 10, 400, 39);
    CHECK(mt::button_rect(bar, mt::Button::Close) == QRectF(22, 23.5, 12, 12));
    CHECK(mt::button_rect(bar, mt::Button::Minimize) == QRectF(42, 23.5, 12, 12));
    CHECK(mt::button_rect(bar, mt::Button::Zoom) == QRectF(62, 23.5, 12, 12));
    CHECK(mt::button_rect(bar, mt::Button::None).isNull());

    CHECK(mt::button_at(bar, {28, 29.5}) == mt::Button::Close);
    CHECK(mt::button_at(bar, {20, 29.5}) == mt::Button::Close);   // just left of the circle
    CHECK(mt::button_at(bar, {48, 29.5}) == mt::Button::Minimize);
    CHECK(mt::button_at(bar, {68, 29.5}) == mt::Button::Zoom);
    CHECK(mt::button_at(bar, {38, 29.5}) == mt::Button::None);    // the gap between close and minimize
    CHECK(mt::button_at(bar, {200, 29.5}) == mt::Button::None);   // the title
    CHECK(mt::button_at(bar, {28, 14}) == mt::Button::None);      // above the circle

    CHECK(mt::buttons_area(bar).contains(QPointF(38, 29.5)));     // the gaps show the symbols too
    CHECK_FALSE(mt::buttons_area(bar).contains(QPointF(90, 29.5)));
}

TEST_CASE("the traffic lights' colours: red, yellow, green; grey without the focus until hovered", "[titlebar]") {
    mt::Look l = light_look();
    CHECK(mt::button_color(mt::Button::Close, l) == QColor(0xff, 0x5f, 0x57));
    CHECK(mt::button_color(mt::Button::Minimize, l) == QColor(0xfe, 0xbc, 0x2e));
    CHECK(mt::button_color(mt::Button::Zoom, l) == QColor(0x28, 0xc8, 0x40));
    l.pressed = mt::Button::Close;
    CHECK(mt::button_color(mt::Button::Close, l).lightness() < QColor(0xff, 0x5f, 0x57).lightness());
    CHECK(mt::button_color(mt::Button::Zoom, l) == QColor(0x28, 0xc8, 0x40));
    l.pressed = mt::Button::None;
    l.active = false;
    const QColor grey = mt::button_color(mt::Button::Close, l);
    CHECK(grey.saturation() == 0);
    CHECK(mt::button_color(mt::Button::Zoom, l) == grey);
    l.dark = true;
    CHECK(mt::button_color(mt::Button::Close, l).lightness() < grey.lightness());
    l.hovered = true;
    CHECK(mt::button_color(mt::Button::Close, l) == QColor(0xff, 0x5f, 0x57));
}

TEST_CASE("the title bar is drawn: the bar's colour, the buttons, the title, rounded top corners and a shadow",
          "[titlebar][ui]") {
    testing::qt_app();
    mt::Look l = light_look();
    const QRectF bar(10, 10, 400, 39);
    const QImage active = draw(l);
    CHECK(at(active, mt::button_rect(bar, mt::Button::Close).center()) == QColor(0xff, 0x5f, 0x57));
    CHECK(at(active, mt::button_rect(bar, mt::Button::Zoom).center()) == QColor(0x28, 0xc8, 0x40));
    CHECK(at(active, {300, 15}) == l.background);  // the bar, right of the title
    CHECK(at(active, {11, 11}).alpha() < 255);     // the rounded corner: the frame's corner pixel is not the bar
    CHECK(at(active, {5, 60}).alpha() > 0);        // the shadow left of the frame
    CHECK(at(active, {0, 60}).alpha() == 0);       // and nothing beyond it

    // the title: some pixels in the middle of the bar are dark (the text colour)
    int ink = 0;
    for (int x = 150; x < 270; ++x) {
        for (int y = 20; y < 40; ++y) {
            ink += active.pixelColor(x, y).lightness() < 128 ? 1 : 0;
        }
    }
    CHECK(ink > 20);

    l.active = false;
    const QImage inactive = draw(l);
    CHECK(at(inactive, mt::button_rect(bar, mt::Button::Close).center()).saturation() == 0);

    l.active = true;
    l.hovered = true;  // the symbols: the close button's centre is the x's ink, darker than the red
    const QImage hovered = draw(l);
    CHECK(at(hovered, mt::button_rect(bar, mt::Button::Close).center()).lightness() <
          QColor(0xff, 0x5f, 0x57).lightness());

    l.rounded = false;  // maximized: square corners, no shadow
    const QImage square = draw(l);
    CHECK(at(square, {5, 60}).alpha() == 0);
    CHECK(at(square, {11, 11}).alpha() == 255);
}

TEST_CASE("the macOS theme asks for the macOS title bar, every other theme for Qt's Adwaita one", "[titlebar][ui]") {
    testing::qt_app();
    ui::themes::apply(theme::Family::MacOs, false);
    CHECK(mt::wanted());
    ui::themes::apply(theme::Family::MacOs, true);
    CHECK(mt::wanted());
    for (theme::Family f : {theme::Family::Classic, theme::Family::Windows, theme::Family::Adwaita,
                            theme::Family::Aurora}) {
        ui::themes::apply(f, false);
        CHECK_FALSE(mt::wanted());
    }
    ui::themes::apply(theme::Family::Classic, false);
}

TEST_CASE("the Wayland title bar is a static plugin in the app, and fileEm asks Qt for it unless told otherwise",
          "[titlebar][ui]") {
    testing::qt_app();
    const QByteArray before = qgetenv("QT_WAYLAND_DECORATION");
    const bool had = qEnvironmentVariableIsSet("QT_WAYLAND_DECORATION");
    bool found = false;
    for (const QStaticPlugin& plugin : QPluginLoader::staticPlugins()) {
        const QJsonObject meta = plugin.metaData();
        if (meta.value(QStringLiteral("IID")).toString().contains(QStringLiteral("QWaylandDecorationFactoryInterface")) &&
            meta.value(QStringLiteral("MetaData")).toObject().value(QStringLiteral("Keys")).toArray().contains(
                QStringLiteral("fileem"))) {
            found = true;
        }
    }
#if defined(__linux__)
    CHECK(ui::own_title_bar_built());  // CI's and the packaged Qt have WaylandClient
#endif
    CHECK(found == ui::own_title_bar_built());

    qunsetenv("QT_WAYLAND_DECORATION");
    ui::use_own_title_bar();
    CHECK(qgetenv("QT_WAYLAND_DECORATION") == (ui::own_title_bar_built() ? QByteArray("fileem") : QByteArray()));
    qputenv("QT_WAYLAND_DECORATION", "bradient");  // the user's choice stays
    ui::use_own_title_bar();
    CHECK(qgetenv("QT_WAYLAND_DECORATION") == "bradient");

    if (had) {
        qputenv("QT_WAYLAND_DECORATION", before);
    } else {
        qunsetenv("QT_WAYLAND_DECORATION");
    }
}

TEST_CASE("every toolbar icon has a symbolic icon name for the system's icon theme", "[toolbar-icons]") {
    CHECK(toolbar_icons::symbolic("mdi2a-arrow-left") == "go-previous-symbolic");
    CHECK(toolbar_icons::symbolic("mdi2d-delete") == "user-trash-symbolic");
    CHECK(toolbar_icons::symbolic("mdi2b-bookmark") == "starred-symbolic");
    CHECK(toolbar_icons::symbolic("mdi2f-folder").empty());  // not a toolbar icon
    CHECK(toolbar_icons::symbolic("").empty());
    for (std::string_view name : {"mdi2a-arrow-left", "mdi2b-bookmark-outline", "mdi2i-information-variant"}) {
        CHECK(toolbar_icons::symbolic(name).ends_with("-symbolic"));
        CHECK(ui::mdi::icon_named(name).isNull() == false);  // and the glyph it stands for exists
    }
}

TEST_CASE("system icons: found in the first theme that has them, in the theme's own folders", "[toolbar-icons][ui]") {
    IconThemes themes;
    const fs::path root = themes.tmp.path();
    make_theme(root, "WhiteSur", "actions/symbolic,places/symbolic",
               {{"go-previous-symbolic", "actions/symbolic"}, {"folder-new-symbolic", "places/symbolic"},
                {"stray-symbolic", "unlisted"}});
    make_theme(root, "Other", "symbolic/actions", {{"go-previous-symbolic", "symbolic/actions"},
                                                   {"go-next-symbolic", "symbolic/actions"}});
    const auto file = [&](const char* theme, const char* dir, const char* name) {
        return QString::fromStdString((root / theme / dir / (std::string(name) + ".svg")).string());
    };
    using ui::system_icons::find;
    CHECK(find(QStringLiteral("go-previous-symbolic"), {QStringLiteral("WhiteSur"), QStringLiteral("Other")}) ==
          file("WhiteSur", "actions/symbolic", "go-previous-symbolic"));
    CHECK(find(QStringLiteral("folder-new-symbolic"), {QStringLiteral("WhiteSur")}) ==
          file("WhiteSur", "places/symbolic", "folder-new-symbolic"));
    CHECK(find(QStringLiteral("go-next-symbolic"), {QStringLiteral("WhiteSur"), QStringLiteral("Other")}) ==
          file("Other", "symbolic/actions", "go-next-symbolic"));
    CHECK(find(QStringLiteral("stray-symbolic"), {QStringLiteral("WhiteSur")}).isEmpty());  // not in Directories
    CHECK(find(QStringLiteral("go-next-symbolic"), {QStringLiteral("NoSuchTheme")}).isEmpty());
    CHECK(find(QString(), {QStringLiteral("WhiteSur")}).isEmpty());

    QIcon::setThemeName(QStringLiteral("Other"));
    CHECK(ui::system_icons::mac_themes() == QStringList{QStringLiteral("WhiteSur"), QStringLiteral("Other")});
    QIcon::setThemeName(QStringLiteral("WhiteSur"));
    CHECK(ui::system_icons::mac_themes() == QStringList{QStringLiteral("WhiteSur")});
}

TEST_CASE("the macOS theme draws the toolbar from WhiteSur's symbolic icons in the toolbar's colour; other themes "
          "keep the glyphs",
          "[toolbar-icons][ui]") {
    IconThemes themes;
    make_theme(themes.tmp.path(), "WhiteSur", "actions/symbolic", {{"go-previous-symbolic", "actions/symbolic"}});
    fs::create_directories(themes.tmp.path() / "home");
    fs::create_directories(themes.tmp.path() / "config");
    qputenv("HOME", QByteArray::fromStdString((themes.tmp.path() / "home").string()));
    qputenv("FILEEM_CONFIG_DIR", QByteArray::fromStdString((themes.tmp.path() / "config").string()));
    qputenv("FILEEM_NO_LAUNCH", "1");
    auto window = std::make_unique<ui::MainWindow>(Session::load(themes.tmp.path() / "config" / "session.properties"));
    window->show();
    REQUIRE(wait_for([&] { return !window->busy(); }));
    QAction* back = window->toolbar_action(QStringLiteral("back"));
    QAction* forward = window->toolbar_action(QStringLiteral("forward"));
    REQUIRE(back != nullptr);
    REQUIRE(forward != nullptr);

    // every toolbar button stands for a symbolic icon (a new button needs a name in core/toolbar_icons)
    for (QAction* a : window->findChild<QToolBar*>(QStringLiteral("toolbar"))->actions()) {
        const QString id = a->property("icon-id").toString();
        if (!id.isEmpty()) {
            INFO(id.toStdString());
            CHECK_FALSE(toolbar_icons::symbolic(id.toStdString()).empty());
        }
    }

    ui::themes::apply(theme::Family::Windows, false);
    CHECK(back->icon().name() == QStringLiteral("mdi2a-arrow-left"));

    ui::themes::apply(theme::Family::MacOs, false);
    CHECK(back->icon().name() == QStringLiteral("go-previous-symbolic"));
    CHECK(forward->icon().name() == QStringLiteral("mdi2a-arrow-right"));  // the theme lacks it: the glyph
    // the icon's square in the toolbar's colour (WhiteSur's own ink is #363636)
    const QImage light = back->icon().pixmap(QSize(18, 18)).toImage();
    CHECK(light.pixelColor(9, 9) == ui::mdi::color("toolbar"));
    CHECK(light.pixelColor(0, 0).alpha() == 0);
    const QImage disabled = back->icon().pixmap(QSize(18, 18), QIcon::Disabled).toImage();
    CHECK(disabled.pixelColor(9, 9) == ui::mdi::color("toolbar", QIcon::Disabled));

    ui::themes::apply(theme::Family::MacOs, true);  // dark: the same icon in the dark toolbar's colour
    const QImage dark = back->icon().pixmap(QSize(18, 18)).toImage();
    CHECK(dark.pixelColor(9, 9) == ui::mdi::color("toolbar"));
    CHECK(dark.pixelColor(9, 9) != light.pixelColor(9, 9));

    ui::themes::apply(theme::Family::Adwaita, false);
    CHECK(back->icon().name() == QStringLiteral("mdi2a-arrow-left"));
    window.reset();
}
