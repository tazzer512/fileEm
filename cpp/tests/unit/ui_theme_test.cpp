// Themes, the app icon and the About box in the window (M15): what the scenarios of themes_session_properties.feature
// and clipboard_and_packaging.feature don't reach: Qt parses every sheet, the toolbar's buttons and the session, the
// restyle reaching windows that are already open, and the theme the session remembers coming back.
#include <QApplication>
#include <QCoreApplication>
#include <QDialog>
#include <QElapsedTimer>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMainWindow>
#include <QMenu>
#include <QPushButton>
#include <QCursor>
#include <QScrollBar>
#include <QTabWidget>
#include <QTableView>
#include <QToolBar>
#include <QTreeView>
#include <catch2/catch_test_macros.hpp>

#include "core/app_info.h"
#include "core/os.h"
#include "core/session.h"
#include "qt_app.h"
#include "temp_dir.h"
#include "ui/bookmarks_window.h"
#include "ui/dialogs.h"
#include "ui/main_window.h"
#include "ui/themes.h"

using namespace fileem;
using fileem::testing::TempDir;
namespace fs = std::filesystem;

namespace {

QStringList* captured = nullptr;

void capture(QtMsgType type, const QMessageLogContext&, const QString& message) {
    // only the style sheet's: the offscreen platform has its own ("does not support propagateSizeHints()")
    if (captured != nullptr && type != QtDebugMsg &&
        (message.contains(QStringLiteral("parse"), Qt::CaseInsensitive) ||
         message.contains(QStringLiteral("style"), Qt::CaseInsensitive))) {
        captured->append(message);
    }
}

/// The warnings Qt gives while it styles a few widgets of every kind the sheets name with `sheet`.
QStringList style_warnings(const QString& sheet) {
    QStringList warnings;
    captured = &warnings;
    const QtMessageHandler before = qInstallMessageHandler(capture);
    {
        QMainWindow window;
        window.setObjectName(QStringLiteral("main-window"));
        auto* bar = window.addToolBar(QStringLiteral("t"));
        bar->setObjectName(QStringLiteral("toolbar"));
        bar->addAction(QStringLiteral("Back"));
        auto* tabs = new QTabWidget;
        tabs->setObjectName(QStringLiteral("tabs"));
        auto* tree = new QTreeView;
        tree->setObjectName(QStringLiteral("folder-tree"));
        auto* table = new QTableView;
        table->setObjectName(QStringLiteral("file-table"));
        tabs->addTab(tree, QStringLiteral("a"));
        tabs->addTab(table, QStringLiteral("b"));
        window.setCentralWidget(tabs);
        auto* field = new QLineEdit(tabs);
        auto* button = new QPushButton(QStringLiteral("OK"), tabs);
        QMenu menu;
        menu.addAction(QStringLiteral("Open"));
        window.setStyleSheet(sheet);
        menu.setStyleSheet(sheet);
        for (QWidget* w : std::initializer_list<QWidget*>{&window, bar, tabs, tree, table, table->horizontalHeader(),
                                                          field, button, &menu}) {
            w->ensurePolished();
        }
    }
    qInstallMessageHandler(before);
    captured = nullptr;
    return warnings;
}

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

struct Fixture {
    TempDir tmp;
    std::unique_ptr<ui::MainWindow> window;

    Fixture() {
        testing::qt_app();
        fs::create_directories(tmp.path() / "home");
        fs::create_directories(tmp.path() / "config");
        qputenv("HOME", QByteArray::fromStdString((tmp.path() / "home").string()));
        qputenv("USERPROFILE", QByteArray::fromStdString((tmp.path() / "home").string()));
        qputenv("FILEEM_CONFIG_DIR", QByteArray::fromStdString((tmp.path() / "config").string()));
        qputenv("FILEEM_NO_LAUNCH", "1");
    }
    ~Fixture() {
        window.reset();
        ui::themes::apply(theme::Family::Classic, false);  // the next tests start from the default
    }

    fs::path session_file() const { return tmp.path() / "config" / "session.properties"; }
    ui::MainWindow& start() {
        window = std::make_unique<ui::MainWindow>(Session::load(session_file()));
        window->show();
        REQUIRE(wait_for([&] { return !window->busy(); }));
        return *window;
    }
    QAction* menu_item(const char* name) {
        return window->theme_menu()->findChild<QAction*>(QString::fromLatin1(name));
    }
};

QColor window_color(theme::Family f, bool dark) {
    return ui::themes::palette(f, dark).color(QPalette::Window);
}

}  // namespace

TEST_CASE("Qt parses every theme sheet without a warning", "[theme][ui]") {
    testing::qt_app();
    // positive control: a broken sheet is reported
    CHECK_FALSE(style_warnings(QStringLiteral("QWidget { color: ")).isEmpty());
    for (theme::Family f : theme::kFamilies) {
        for (const bool dark : {false, true}) {
            INFO(std::string(theme::id(f)) + (dark ? " dark" : " light"));
            std::set<std::string> missing;
            const QString sheet = ui::themes::style_sheet(f, dark, &missing);
            CHECK(missing.empty());
            CHECK(style_warnings(sheet).isEmpty());
            if (f != theme::Family::Classic) {
                CHECK(sheet.size() > ui::themes::app_sheet().size() + 1000);  // the resources are there
            }
        }
    }
}

TEST_CASE("every theme draws its scroll bars' handle in its own colour, on a clear track", "[theme][ui]") {
    testing::qt_app();
    for (theme::Family f : theme::kFamilies) {
        if (f == theme::Family::Classic) {
            continue;  // the platform style's own scroll bars
        }
        for (const bool dark : {false, true}) {
            INFO(std::string(theme::id(f)) + (dark ? " dark" : " light"));
            ui::themes::apply(f, dark);
            const QColor handle(QString::fromStdString(ui::themes::current_colors().at("subtle")));
            QWidget host;
            host.resize(40, 220);
            auto* bar = new QScrollBar(Qt::Vertical, &host);
            bar->setGeometry(0, 0, 12, 200);
            bar->setRange(0, 100);
            bar->setPageStep(20);  // the handle takes a sixth of the bar, at the top
            bar->setValue(0);
            QCursor::setPos(0, 0);
            host.move(400, 300);  // away from the cursor: a handle under it is drawn in the hover colour
            host.show();
            QCoreApplication::processEvents();
            REQUIRE_FALSE(bar->underMouse());
            const QImage img = bar->grab().toImage();
            const qreal dpr = img.devicePixelRatio();
            const auto at = [&](int x, int y) { return img.pixelColor(QPoint(int(x * dpr), int(y * dpr))).rgb(); };
            CHECK(at(6, 15) == handle.rgb());  // the handle
            CHECK(at(6, 150) != handle.rgb());  // the track below it
            CHECK(bar->sizeHint().width() == 12);
            bar->setValue(100);
            QCoreApplication::processEvents();
            const QImage end = bar->grab().toImage();
            CHECK(end.pixelColor(QPoint(int(6 * dpr), int(185 * dpr))).rgb() == handle.rgb());  // it moves down
        }
    }
    ui::themes::apply(theme::Family::Classic, false);
}

TEST_CASE("the palette button's themes and modes restyle the open windows and go into the session",
          "[theme][ui]") {
    Fixture f;
    ui::MainWindow& w = f.start();
    QWidget own;  // a window of its own, with its own sheet
    own.setStyleSheet(QStringLiteral("QLabel { margin: 3px; }"));
    own.show();
    f.menu_item("theme-windows")->trigger();
    CHECK(ui::themes::family() == theme::Family::Windows);
    CHECK(qApp->styleSheet() == ui::themes::style_sheet(theme::Family::Windows, false));
    CHECK(w.palette().color(QPalette::Window) == window_color(theme::Family::Windows, false));
    CHECK(own.palette().color(QPalette::Window) == window_color(theme::Family::Windows, false));
    CHECK(own.styleSheet() == QStringLiteral("QLabel { margin: 3px; }"));
    CHECK(w.services().session->get("theme.name") == "windows");

    CHECK(w.toolbar_action(QStringLiteral("mode")) == nullptr);  // the menu has both modes: no button of their own
    f.menu_item("theme-dark")->trigger();
    CHECK(ui::themes::dark());
    CHECK(ui::themes::family() == theme::Family::Windows);
    CHECK(w.palette().color(QPalette::Window) == window_color(theme::Family::Windows, true));
    CHECK(w.services().session->get("theme.dark") == "true");

    f.menu_item("theme-light")->trigger();
    CHECK_FALSE(ui::themes::dark());
    f.menu_item("theme-classic")->trigger();
    CHECK(qApp->styleSheet() == ui::themes::app_sheet());
    CHECK(ui::themes::applied_sheets().empty());
}

TEST_CASE("the palette menu marks the current theme, also after another change of it", "[theme][ui]") {
    Fixture f;
    ui::MainWindow& w = f.start();
    ui::themes::apply(theme::Family::Adwaita, false);
    ui::themes::apply(true);
    w.theme_menu();
    CHECK(f.menu_item("theme-adwaita")->isChecked());
    CHECK(f.menu_item("theme-dark")->isChecked());
    CHECK_FALSE(f.menu_item("theme-classic")->isChecked());
    CHECK_FALSE(f.menu_item("theme-light")->isChecked());
    CHECK(f.window->theme_menu()->actions().size() == 5 + 1 + 2);  // families, a separator, the modes
}

TEST_CASE("the session's theme comes back with the window; an unknown one is Classic", "[theme][ui]") {
    Fixture f;
    {
        auto s = Session::load(f.session_file());
        s->put("theme.name", "aurora");
        s->put_bool("theme.dark", true);
        s->save();
    }
    f.start();
    CHECK(ui::themes::family() == theme::Family::Aurora);
    CHECK(ui::themes::dark());
    f.window.reset();
    {
        auto s = Session::load(f.session_file());
        s->put("theme.name", "no-such-theme");
        s->save();
    }
    f.start();
    CHECK(ui::themes::family() == theme::Family::Classic);
}

TEST_CASE("re-applying the current theme leaves the style sheet alone", "[theme][ui]") {
    testing::qt_app();
    ui::themes::apply(theme::Family::MacOs, true);
    qApp->setStyleSheet(qApp->styleSheet() + QStringLiteral("\n/* marker */"));
    ui::themes::apply(theme::Family::MacOs, true);  // no restyle of every window
    CHECK(qApp->styleSheet().endsWith(QStringLiteral("/* marker */")));
    ui::themes::apply(theme::Family::Classic, false);
    CHECK_FALSE(qApp->styleSheet().contains(QStringLiteral("marker")));
}

TEST_CASE("the app icon: 8 sizes, loaded once; windows and dialogs have it", "[theme][ui]") {
    Fixture f;
    const QIcon& icon = ui::themes::app_icon();
    const QList<QSize> sizes = icon.availableSizes();
    CHECK(sizes.size() == 8);
    for (int px : {16, 24, 32, 48, 64, 128, 256, 512}) {
        const QPixmap p = icon.pixmap(QSize(px, px));
        CHECK(p.size() == QSize(px, px));
        CHECK_FALSE(p.toImage().pixelColor(px / 2, px / 2).alpha() == 0);  // a picture, not an empty square
    }
    ui::themes::app_icon();
    CHECK(ui::themes::app_icon_loads() == 1);
    ui::MainWindow& w = f.start();
    CHECK(w.windowIcon().cacheKey() == icon.cacheKey());
    QDialog* d = ui::dialogs::info(nullptr, "Test", "No owner");
    CHECK(d->windowIcon().availableSizes().size() == 8);
    delete d;  // no owner takes it along, and no event loop runs its deleteLater after a close

    // On macOS there is no application icon (it would replace the Dock's sharp bundle icon with a blurry one), so
    // every window sets its own: none may lean on the application's.
    CHECK(QApplication::windowIcon().isNull() == os::is_mac());
    const QIcon app = QApplication::windowIcon();
    QApplication::setWindowIcon(QIcon());
    QWidget* bookmarks = w.manage_bookmarks();
    QDialog* lone = ui::dialogs::info(nullptr, "Test", "No application icon");
    CHECK(bookmarks->windowIcon().availableSizes().size() == 8);
    CHECK(lone->windowIcon().availableSizes().size() == 8);
    delete lone;
    QApplication::setWindowIcon(app);
}

TEST_CASE("the info button: its tooltip has the version, the About box the rest", "[about][ui]") {
    Fixture f;
    ui::MainWindow& w = f.start();
    QAction* about = w.toolbar_action(QStringLiteral("about"));
    REQUIRE(about != nullptr);
    CHECK(about->toolTip().contains(QString::fromStdString(std::string(app_info::version()))));
    about->trigger();
    QDialog* box = w.findChild<QDialog*>(QStringLiteral("about"));
    REQUIRE(box != nullptr);
    CHECK(box->isVisible());
    QString text;
    for (QLabel* l : box->findChildren<QLabel*>()) {
        text += l->text();
    }
    CHECK(text.contains(QStringLiteral("Version ") + QString::fromStdString(std::string(app_info::version()))));
    CHECK(text.contains(QStringLiteral("Qt ") + QString::fromLatin1(qVersion())));
    CHECK(text.contains(QSysInfo::prettyProductName()));
    box->close();
}

TEST_CASE("the About text: version, build date, then Qt and the system", "[about]") {
    const std::string text = app_info::about("6.8.3", "Linux (x86_64)");
    CHECK(text.rfind("Version " + std::string(app_info::version()) + "\nBuilt " + std::string(app_info::build_date()) +
                         "\n\nQt 6.8.3\nLinux (x86_64)",
                     0) == 0);
    CHECK(app_info::about("", "X").find("Qt ?") != std::string::npos);
}
