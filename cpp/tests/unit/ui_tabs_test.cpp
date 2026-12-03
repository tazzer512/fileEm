// Tabs, the second side, the F-key bar and the session of the window (M8). The Java app covers these
// through MainWindowUiTest only; the scenarios in spec/features/ui/tabs_and_dual_pane.feature and
// themes_session_properties.feature drive the same code, these pin the details.
#include <QApplication>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPushButton>
#include <QTabBar>
#include <QTest>
#include <catch2/catch_test_macros.hpp>
#include <atomic>
#include <condition_variable>
#include <csignal>
#include <fstream>
#include <mutex>
#include <thread>

#include "core/session.h"
#include "platform/dir_watcher.h"
#include "qt_app.h"
#include "temp_dir.h"
#include "ui/dialogs.h"
#include "ui/explorer_side.h"
#include "ui/folder_tree.h"
#include "ui/main_window.h"
#include "ui/progress_window.h"
#include "ui/termination.h"
#ifndef _WIN32
#include <unistd.h>
#endif

using namespace fileem;
using fileem::testing::TempDir;
namespace fs = std::filesystem;

namespace {

bool wait_for(const std::function<bool()>& done, int timeout_ms = 10000) {
    QElapsedTimer t;
    t.start();
    while (!done() && t.elapsed() < timeout_ms) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    }
    return done();
}

std::string text_of(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(in)), {});
}

/// A window on a temp session; HOME and the config folder are temp too (never the user's own).
struct Fixture {
    TempDir tmp;
    fs::path session_file = tmp.path() / "config" / "session.properties";
    std::unique_ptr<ui::MainWindow> window;

    Fixture() {
        fs::create_directories(tmp.path() / "home");
        fs::create_directories(tmp.path() / "config");
        qputenv("HOME", QByteArray::fromStdString((tmp.path() / "home").string()));
        qputenv("USERPROFILE", QByteArray::fromStdString((tmp.path() / "home").string()));
        qputenv("FILEEM_CONFIG_DIR", QByteArray::fromStdString((tmp.path() / "config").string()));
        qputenv("FILEEM_NO_LAUNCH", "1");
    }
    fs::path folder(const std::string& name) {
        fs::create_directories(tmp.path() / name);
        return tmp.path() / name;
    }
    void start() {
        window = std::make_unique<ui::MainWindow>(Session::load(session_file));
        window->show();
        window->activateWindow();
        wait_idle();
    }
    void wait_idle() {
        wait_for([&] { return !window->busy(); });
        for (int i = 0; i < 3; ++i) {
            QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        }
    }
    void show_in(ui::FileTab* tab, const fs::path& dir) {
        tab->navigate_to(dir);
        REQUIRE(wait_for([&] { return tab->current_dir() == dir && !tab->navigating(); }));
    }
    /// Back in the list, like a user clicking into the window after a dialog (the offscreen platform
    /// doesn't always give the window the activation back).
    void focus_list() {
        window->activateWindow();
        wait_for([&] { return window->isActiveWindow(); }, 1000);
        window->tab()->focus_table();
    }
    void key(Qt::Key key, Qt::KeyboardModifiers mods = {}) {
        QTest::keyClick(window->windowHandle(), key, mods);
        QCoreApplication::processEvents();
    }
    ui::ExplorerSide& left() { return window->left(); }
    ui::ExplorerSide& right() { return window->right(); }
    static QDialog* dialog() {
        for (QWidget* w : QApplication::topLevelWidgets()) {
            auto* d = qobject_cast<QDialog*>(w);
            if (d != nullptr && d->isVisible() && d->objectName() == QStringLiteral("dialog")) {
                return d;
            }
        }
        return nullptr;
    }
    static void click(const QString& button) {
        REQUIRE(wait_for([] { return dialog() != nullptr; }));
        for (QPushButton* b : dialog()->findChildren<QPushButton*>()) {
            if (b->text() == button) {
                b->click();
                return;
            }
        }
        FAIL("no button " << button.toStdString());
    }
};

}  // namespace

// ---- tabs ----

TEST_CASE("a side opens tabs and never closes the last one", "[ui][qt][tabs]") {
    testing::qt_app();
    Fixture f;
    f.start();
    ui::ExplorerSide& side = f.left();
    REQUIRE(side.tab_count() == 1);
    side.close_active_tab();
    CHECK(side.tab_count() == 1);

    ui::FileTab* second = side.new_tab(f.folder("b"), true);
    CHECK(side.tab_count() == 2);
    CHECK(side.active_tab() == second);
    f.show_in(second, f.tmp.path() / "b");
    CHECK(side.tab_title(1) == "b");
    CHECK(testing::tooltip_shows(side.tab_widget()->tabToolTip(1)).toStdString() == (f.tmp.path() / "b").string());

    side.close_active_tab();
    CHECK(side.tab_count() == 1);
    side.close_active_tab();
    CHECK(side.tab_count() == 1);
}

TEST_CASE("a new tab opens in the view of the active tab, not with its item sizes", "[ui][qt][tabs]") {
    testing::qt_app();
    Fixture f;
    f.start();
    f.left().active_tab()->set_view_id("tiles");
    f.left().active_tab()->set_size_steps("tiles:-0.5");
    ui::FileTab* fresh = f.left().new_tab(f.folder("a"), true);
    CHECK(fresh->view_id() == "tiles");
    CHECK(fresh->size_steps().empty());  // Java: ExplorerSide.newTab only passes the view mode on
}

TEST_CASE("Ctrl+T opens a tab on the current folder, Ctrl+W closes it, never the last", "[ui][qt][tabs]") {
    testing::qt_app();
    Fixture f;
    f.start();
    f.show_in(f.window->tab(), f.folder("here"));
    f.key(Qt::Key_T, Qt::ControlModifier);
    REQUIRE(wait_for([&] { return f.left().tab_count() == 2; }));
    CHECK(f.left().active_tab()->saved_dir() == f.tmp.path() / "here");
    f.key(Qt::Key_W, Qt::ControlModifier);
    CHECK(f.left().tab_count() == 1);
    f.key(Qt::Key_W, Qt::ControlModifier);
    CHECK(f.left().tab_count() == 1);
}

TEST_CASE("the tab menu duplicates, opens on the other side and closes", "[ui][qt][tabs]") {
    testing::qt_app();
    Fixture f;
    f.start();
    ui::FileTab* only = f.left().active_tab();
    f.show_in(only, f.folder("a"));
    const auto menu = f.left().tab_menu(only);
    QStringList texts;
    for (QAction* a : menu->actions()) {
        if (!a->isSeparator()) {
            texts << a->text();
            if (a->text().startsWith(QStringLiteral("Close"))) {
                CHECK_FALSE(a->isEnabled());  // a single tab can't be closed
            }
        }
    }
    CHECK(texts == QStringList{"Duplicate tab", "Open in other side", "Close tab", "Close other tabs"});

    menu->actions().first()->trigger();  // duplicate
    REQUIRE(f.left().tab_count() == 2);
    CHECK(f.left().tabs()[1]->saved_dir() == f.tmp.path() / "a");

    const auto two = f.left().tab_menu(only);
    for (QAction* a : two->actions()) {
        if (a->text() == QStringLiteral("Close tab") || a->text() == QStringLiteral("Close other tabs")) {
            CHECK(a->isEnabled());
        }
        if (a->text() == QStringLiteral("Close other tabs")) {
            a->trigger();
        }
    }
    CHECK(f.left().tab_count() == 1);
    CHECK(f.left().active_tab() == only);

    std::vector<fs::path> asked;
    QObject::connect(&f.left(), &ui::ExplorerSide::open_in_other_side_requested, &f.left(),
                     [&asked](const fs::path& p) { asked.push_back(p); });
    const auto last = f.left().tab_menu(only);
    for (QAction* a : last->actions()) {
        if (a->text() == QStringLiteral("Open in other side")) {
            a->trigger();
        }
    }
    REQUIRE(asked.size() == 1);
    CHECK(asked[0] == f.tmp.path() / "a");
}

TEST_CASE("moving a tab reorders the strip and keeps the shown tab", "[ui][qt][tabs]") {
    testing::qt_app();
    Fixture f;
    f.start();
    f.left().new_tab(f.folder("b"), false);
    f.left().new_tab(f.folder("c"), true);
    f.wait_idle();
    f.left().move_tab(2, 0);
    CHECK(f.left().tabs()[0]->saved_dir() == f.tmp.path() / "c");
    CHECK(f.left().active_tab() == f.left().tabs()[0]);
    f.left().save(*f.window->services().session);
    CHECK(f.window->services().session->get("left.tab.0") == (f.tmp.path() / "c").string());
    CHECK(f.window->services().session->get_int("left.selected", -1) == 0);
}

// ---- session ----

TEST_CASE("a side saves every tab with its view and restores them", "[ui][qt][tabs][session]") {
    testing::qt_app();
    Fixture f;
    const fs::path a = f.folder("a");
    const fs::path b = f.folder("b");
    {
        auto s = Session::load(f.session_file);
        s->put("left.tabs", "2");
        s->put("left.selected", "1");
        s->put("left.tab.0", a.string());
        s->put("left.tab.0.view", "tiles");
        s->put("left.tab.0.size", "tiles:-0.5");
        s->put("left.tab.1", b.string());
        s->put("left.treeWidth", "300");
        s->put("dual", "true");
        s->save();
    }
    f.start();
    REQUIRE(wait_for([&] { return f.left().tab_count() == 2; }));
    CHECK(f.left().active_tab() == f.left().tabs()[1]);
    CHECK(f.left().tabs()[0]->view_id() == "tiles");
    CHECK(f.left().tabs()[0]->size_steps() == "tiles:-0.5");
    CHECK(f.left().tabs()[1]->view_id() == "details");
    CHECK(f.window->is_dual());
    CHECK(f.right().isVisible());
    REQUIRE(wait_for([&] { return f.left().tree_width() == 300; }));

    f.window->save_session();
    const auto fresh = Session::load(f.session_file);
    CHECK(fresh->get("left.tabs") == "2");
    CHECK(fresh->get("left.selected") == "1");
    CHECK(fresh->get("left.tab.0") == a.string());
    CHECK(fresh->get("left.tab.0.view") == "tiles");
    CHECK(fresh->get("left.tab.0.size") == "tiles:-0.5");
    CHECK(fresh->get("left.tab.1") == b.string());
    CHECK(fresh->get("left.tab.1.view") == "details");
    CHECK_FALSE(fresh->get("left.tab.1.size").has_value());
    CHECK(fresh->get("left.treeWidth") == "300");
    CHECK(fresh->get("dual") == "true");
}

TEST_CASE("saving drops the keys of tabs that are gone and keeps what it doesn't know", "[ui][qt][tabs][session]") {
    testing::qt_app();
    Fixture f;
    {
        auto s = Session::load(f.session_file);
        s->put("left.tabs", "3");
        s->put("left.tab.0", f.folder("a").string());
        s->put("left.tab.1", f.folder("b").string());
        s->put("left.tab.2", f.folder("c").string());
        s->put("left.tab.2.view", "list");
        s->put("preview.enabled", "true");
        s->put("split.preview", "0.7");
        s->put("theme.name", "aurora");
        s->save();
    }
    f.start();
    REQUIRE(wait_for([&] { return f.left().tab_count() == 3; }));
    f.left().close_tab(f.left().tabs()[2]);
    f.window->save_session();
    const auto fresh = Session::load(f.session_file);
    CHECK(fresh->get("left.tabs") == "2");
    CHECK_FALSE(fresh->get("left.tab.2").has_value());
    CHECK_FALSE(fresh->get("left.tab.2.view").has_value());
    CHECK(fresh->get("preview.enabled") == "true");
    CHECK(fresh->get("split.preview") == "0.7");
    CHECK(fresh->get("theme.name") == "aurora");
}

TEST_CASE("blank or missing tab entries are skipped and a side always has a tab", "[ui][qt][tabs][session]") {
    testing::qt_app();
    Fixture f;
    {
        auto s = Session::load(f.session_file);
        s->put("left.tabs", "3");
        s->put("left.tab.0", "   ");
        s->put("left.tab.2", f.folder("c").string());
        s->put("left.selected", "7");  // out of range: the last tab
        s->put("right.tabs", "0");
        s->save();
    }
    f.start();
    REQUIRE(wait_for([&] { return f.left().tab_count() == 1; }));
    CHECK(f.left().active_tab()->saved_dir() == f.tmp.path() / "c");
    CHECK(f.right().tab_count() == 1);  // nothing saved: one tab on the home folder
    CHECK(f.right().active_tab()->saved_dir() == f.tmp.path() / "home");
}

TEST_CASE("a tab that did not finish listing is saved with the folder it was opening", "[ui][qt][tabs][session]") {
    testing::qt_app();
    Fixture f;
    const fs::path a = f.folder("a");
    {
        auto s = Session::load(f.session_file);
        s->put("left.tabs", "1");
        s->put("left.tab.0", a.string());
        s->save();
    }
    f.window = std::make_unique<ui::MainWindow>(Session::load(f.session_file));  // not shown, not listed yet
    f.window->save_session();
    CHECK(Session::load(f.session_file)->get("left.tab.0") == a.string());  // not the home folder
}

TEST_CASE("the window geometry comes back (Java writes the numbers as doubles)", "[ui][qt][session]") {
    testing::qt_app();
    Fixture f;
    {
        auto s = Session::load(f.session_file);
        s->put_double("window.w", 900);
        s->put_double("window.h", 650);
        s->save();
    }
    f.start();
    CHECK(f.window->width() == 900);
    CHECK(f.window->height() == 650);
}

// ---- the second side ----

TEST_CASE("F9 shows the second side, Tab switches sides, F9 again hides it", "[ui][qt][dual]") {
    testing::qt_app();
    Fixture f;
    f.start();
    CHECK_FALSE(f.window->is_dual());
    CHECK_FALSE(f.right().isVisible());
    f.key(Qt::Key_F9);
    CHECK(f.window->is_dual());
    CHECK(f.right().isVisible());
    CHECK(&f.window->active_side() == &f.left());
    CHECK(f.window->services().session->get_bool("dual", false));

    f.key(Qt::Key_Tab);
    CHECK(&f.window->active_side() == &f.right());
    CHECK(f.window->tab() == f.right().active_tab());
    f.key(Qt::Key_Tab);
    CHECK(&f.window->active_side() == &f.left());

    f.key(Qt::Key_Tab);  // active: right
    f.key(Qt::Key_F9);
    CHECK_FALSE(f.window->is_dual());
    CHECK_FALSE(f.right().isVisible());
    CHECK(&f.window->active_side() == &f.left());  // the hidden side can't stay active
}

// C++ only (asked for 2026-12-02): Tab goes round the tree and the files; Shift+Tab back.
TEST_CASE("without the second side Tab moves between the tree and the files", "[ui][qt][dual]") {
    testing::qt_app();
    Fixture f;
    f.start();
    f.window->tab()->focus_table();
    QCoreApplication::processEvents();
    REQUIRE(f.window->tab()->is_list_widget(QApplication::focusWidget()));
    f.key(Qt::Key_Tab);
    CHECK(QApplication::focusWidget() == &f.left().tree());
    CHECK(&f.window->active_side() == &f.left());
    f.key(Qt::Key_Tab);
    CHECK(f.window->tab()->is_list_widget(QApplication::focusWidget()));
    f.key(Qt::Key_Backtab, Qt::ShiftModifier);
    CHECK(QApplication::focusWidget() == &f.left().tree());
    f.window->switch_side();
    CHECK(&f.window->active_side() == &f.left());
}

TEST_CASE("with both sides Tab goes round the tree, the files and the second side's files", "[ui][qt][dual]") {
    testing::qt_app();
    Fixture f;
    f.start();
    f.window->set_dual(true);
    f.window->tab()->focus_table();
    QCoreApplication::processEvents();
    const auto in_files = [&](ui::ExplorerSide& side) {
        return side.active_tab()->is_list_widget(QApplication::focusWidget());
    };
    REQUIRE(in_files(f.left()));
    f.key(Qt::Key_Tab);
    CHECK(in_files(f.right()));
    CHECK(&f.window->active_side() == &f.right());
    f.key(Qt::Key_Tab);
    CHECK(QApplication::focusWidget() == &f.left().tree());
    CHECK(&f.window->active_side() == &f.left());
    f.key(Qt::Key_Tab);
    CHECK(in_files(f.left()));
    // Shift+Tab goes back round
    f.key(Qt::Key_Backtab, Qt::ShiftModifier);
    CHECK(QApplication::focusWidget() == &f.left().tree());
    f.key(Qt::Key_Backtab, Qt::ShiftModifier);
    CHECK(in_files(f.right()));
    f.key(Qt::Key_Backtab, Qt::ShiftModifier);
    CHECK(in_files(f.left()));
    // from the second side's tree (clicked into): forward to its files, back to the left files
    f.right().tree().setFocus();
    f.window->set_active_side(&f.right());
    QCoreApplication::processEvents();
    f.key(Qt::Key_Tab);
    CHECK(in_files(f.right()));
    f.right().tree().setFocus();
    QCoreApplication::processEvents();
    f.key(Qt::Key_Backtab, Qt::ShiftModifier);
    CHECK(in_files(f.left()));
}

TEST_CASE("the active side follows a press in it", "[ui][qt][dual]") {
    testing::qt_app();
    Fixture f;
    f.start();
    f.window->set_dual(true);
    f.wait_idle();
    QWidget* viewport = f.right().active_tab()->table()->viewport();
    QTest::mouseClick(viewport->window()->windowHandle(), Qt::LeftButton, Qt::NoModifier,
                      viewport->mapTo(viewport->window(), QPoint(viewport->width() - 5, viewport->height() - 5)));
    CHECK(&f.window->active_side() == &f.right());
    CHECK(f.right().is_active());
    CHECK_FALSE(f.left().is_active());
}

TEST_CASE("open in other side shows the second side on that folder", "[ui][qt][dual]") {
    testing::qt_app();
    Fixture f;
    f.start();
    const fs::path target = f.folder("elsewhere");
    f.window->open_in_other_side(target);
    CHECK(f.window->is_dual());
    CHECK(&f.window->active_side() == &f.right());
    REQUIRE(wait_for([&] { return f.right().active_tab()->current_dir() == target; }));
}

TEST_CASE("the split between the sides and the tree width are saved and come back", "[ui][qt][dual][session]") {
    testing::qt_app();
    Fixture f;
    {
        auto s = Session::load(f.session_file);
        s->put("dual", "true");
        s->put_double("split.sides", 0.25);
        s->save();
    }
    f.start();
    f.window->resize(1000, 600);
    REQUIRE(wait_for([&] {
        const auto sizes = f.window->sides_splitter()->sizes();
        return sizes.size() == 2 && sizes[0] > 0 && std::abs(double(sizes[0]) / (sizes[0] + sizes[1]) - 0.25) < 0.03;
    }));
    f.window->save_session();
    const double saved = Session::load(f.session_file)->get_double("split.sides", 0);
    CHECK(std::abs(saved - 0.25) < 0.03);
}

// ---- F5 / F6 and the F-key bar ----

TEST_CASE("F5 and F6 need the second side; the F-key bar follows", "[ui][qt][dual]") {
    testing::qt_app();
    Fixture f;
    fs::create_directories(f.tmp.path() / "from");
    testing::write_file(f.tmp.path() / "from" / "a.txt", "a");
    f.start();
    f.show_in(f.window->tab(), f.tmp.path() / "from");
    f.window->tab()->table()->restore_selection({f.tmp.path() / "from" / "a.txt"}, true);
    const QPushButton* f5 = f.window->fkey_button(QStringLiteral("F5"));
    const QPushButton* f6 = f.window->fkey_button(QStringLiteral("F6"));
    REQUIRE(f5 != nullptr);
    REQUIRE(f6 != nullptr);
    CHECK_FALSE(f5->isEnabled());
    CHECK_FALSE(f6->isEnabled());
    f.window->tab()->focus_table();
    f.key(Qt::Key_F5);
    f.key(Qt::Key_F6);
    CHECK(Fixture::dialog() == nullptr);

    f.key(Qt::Key_F9);
    CHECK(f5->isEnabled());
    CHECK(f6->isEnabled());
    f.key(Qt::Key_F9);
    CHECK_FALSE(f5->isEnabled());
}

TEST_CASE("F5 asks for a target prefilled with the other side's folder and copies", "[ui][qt][dual]") {
    testing::qt_app();
    Fixture f;
    const fs::path from = f.folder("from");
    const fs::path to = f.folder("to");
    testing::write_file(from / "a.txt", "a");
    f.start();
    f.window->set_dual(true);
    f.show_in(f.left().active_tab(), from);
    f.show_in(f.right().active_tab(), to);
    f.left().active_tab()->table()->restore_selection({from / "a.txt"}, true);
    f.left().active_tab()->focus_table();
    f.key(Qt::Key_F5);
    REQUIRE(wait_for([] { return Fixture::dialog() != nullptr; }));
    auto* editor = Fixture::dialog()->findChild<QLineEdit*>(QStringLiteral("dialog-editor"));
    REQUIRE(editor != nullptr);
    CHECK(editor->text().toStdString() == to.string());
    CHECK(editor->selectedText() == editor->text());
    Fixture::click(QStringLiteral("OK"));
    REQUIRE(wait_for([&] { return fs::exists(to / "a.txt"); }));
    CHECK(fs::exists(from / "a.txt"));
    REQUIRE(wait_for([&] { return f.right().active_tab()->shown_names() == std::vector<std::string>{"a.txt"}; }));
}

TEST_CASE("F6 moves to an edited target and an unknown or blank target does nothing", "[ui][qt][dual]") {
    testing::qt_app();
    Fixture f;
    const fs::path from = f.folder("from");
    const fs::path other = f.folder("other");
    testing::write_file(from / "a.txt", "a");
    testing::write_file(from / "b.txt", "b");
    f.start();
    f.window->set_dual(true);
    f.show_in(f.left().active_tab(), from);
    f.left().active_tab()->table()->restore_selection({from / "a.txt"}, true);
    f.focus_list();
    f.key(Qt::Key_F6);
    REQUIRE(wait_for([] { return Fixture::dialog() != nullptr; }));
    Fixture::dialog()
        ->findChild<QLineEdit*>(QStringLiteral("dialog-editor"))
        ->setText(QString::fromStdString((f.tmp.path() / "nope").string()));
    Fixture::click(QStringLiteral("OK"));
    REQUIRE(wait_for([] {
        QDialog* d = Fixture::dialog();
        return d != nullptr && d->findChild<QLabel*>() != nullptr &&
               d->findChild<QLabel*>()->text().contains(QStringLiteral("does not exist"));
    }));
    Fixture::click(QStringLiteral("OK"));
    CHECK(fs::exists(from / "a.txt"));  // nothing happened
    REQUIRE(wait_for([] { return Fixture::dialog() == nullptr; }));

    f.focus_list();
    f.key(Qt::Key_F6);
    REQUIRE(wait_for([] { return Fixture::dialog() != nullptr; }));
    Fixture::dialog()->findChild<QLineEdit*>(QStringLiteral("dialog-editor"))->setText(QStringLiteral("   "));
    Fixture::click(QStringLiteral("OK"));
    f.wait_idle();
    CHECK(Fixture::dialog() == nullptr);
    CHECK(fs::exists(from / "a.txt"));

    f.focus_list();
    f.key(Qt::Key_F6);
    REQUIRE(wait_for([] { return Fixture::dialog() != nullptr; }));
    Fixture::dialog()
        ->findChild<QLineEdit*>(QStringLiteral("dialog-editor"))
        ->setText(QString::fromStdString(other.string()));
    Fixture::click(QStringLiteral("OK"));
    REQUIRE(wait_for([&] { return fs::exists(other / "a.txt") && !fs::exists(from / "a.txt"); }));
}

TEST_CASE("an F-key button does what its key does and gives the list the focus", "[ui][qt][dual]") {
    testing::qt_app();
    Fixture f;
    const fs::path dir = f.folder("d");
    testing::write_file(dir / "a.txt", "a");
    f.start();
    f.show_in(f.window->tab(), dir);
    f.window->tab()->table()->restore_selection({dir / "a.txt"}, true);
    f.window->tab()->filter()->setFocus();
    QTest::mouseClick(f.window->fkey_button(QStringLiteral("F2")), Qt::LeftButton);
    REQUIRE(wait_for([] { return Fixture::dialog() != nullptr; }));
    CHECK(QApplication::focusWidget() != nullptr);
    Fixture::click(QStringLiteral("Cancel"));
    REQUIRE(wait_for([&] { return Fixture::dialog() == nullptr; }));
    CHECK(f.window->tab()->table()->hasFocus());

    f.window->fkey_button(QStringLiteral("F9"))->click();
    CHECK(f.window->is_dual());
    f.window->fkey_button(QStringLiteral("Tab"))->click();
    CHECK(&f.window->active_side() == &f.right());
    CHECK(f.window->fkey_button(QStringLiteral("F2"))->text() == "F2 Rename");
}

TEST_CASE("both lists stay usable in a narrow window", "[ui][qt][dual]") {
    testing::qt_app();
    Fixture f;
    f.start();
    f.window->set_dual(true);
    f.window->resize(640, 500);
    REQUIRE(wait_for([&] {
        return f.left().active_tab()->width() >= 150 && f.right().active_tab()->width() >= 150 &&
               f.window->width() == 640;
    }));
    CHECK(f.left().active_tab()->width() >= 150);
    CHECK(f.right().active_tab()->width() >= 150);
}

// ---- refreshing and ending ----

TEST_CASE("a finished operation refreshes the tabs of both sides, not only the active one", "[ui][qt][dual]") {
    testing::qt_app();
    Fixture f;
    const fs::path to = f.folder("to");
    testing::write_file(f.tmp.path() / "x.txt", "x");
    f.start();
    f.window->services().watching = false;  // only the explicit refresh can show the file
    f.window->set_dual(true);
    f.show_in(f.left().active_tab(), to);
    f.show_in(f.right().active_tab(), to);
    f.left().active_tab()->stop_watching();
    f.right().active_tab()->stop_watching();
    f.left().new_tab(to, false);
    f.wait_idle();
    f.window->run_operation(ops::Kind::Copy, {f.tmp.path() / "x.txt"}, to);
    REQUIRE(wait_for([&] { return !f.window->operations_running(); }));
    for (ui::ExplorerSide* side : {&f.left(), &f.right()}) {
        for (ui::FileTab* t : side->tabs()) {
            REQUIRE(wait_for([&] { return t->shown_names() == std::vector<std::string>{"x.txt"}; }));
        }
    }
}

TEST_CASE("terminate saves the session first and closes without asking", "[ui][qt][session]") {
    testing::qt_app();
    Fixture f;
    f.start();
    const fs::path moved = f.folder("moved");
    f.show_in(f.window->tab(), moved);
    f.window->autosave().stop();  // only terminate() can write it now
    f.window->terminate();
    CHECK(Session::load(f.session_file)->get("left.tab.0") == moved.string());
    REQUIRE(wait_for([&] { return !f.window->isVisible(); }));
}

TEST_CASE("terminate cancels running operations and waits for their cleanup", "[ui][qt][ops]") {
    testing::qt_app();
    Fixture f;
    const fs::path from = f.folder("from");
    const fs::path to = f.folder("to");
    testing::write_file(from / "a.txt", "new");
    testing::write_file(to / "a.txt", "old");
    f.start();
    const ops::Handle h = f.window->run_operation(ops::Kind::Copy, {from / "a.txt"}, to);  // asks about the conflict
    REQUIRE(wait_for([&] {
        auto* pw = f.window->operations().progress_window();
        return pw != nullptr && pw->is_asking(f.window->operations().row_id(h));
    }));
    f.window->terminate();
    REQUIRE(wait_for([&] { return !f.window->isVisible(); }, 5000));
    CHECK(h.state() == ops::State::Cancelled);
    CHECK(text_of(to / "a.txt") == "old");
    CHECK_FALSE(f.window->operations_abandoned());
}

#ifndef _WIN32
TEST_CASE("SIGTERM ends the app the clean way", "[ui][qt][session]") {
    testing::qt_app();
    Fixture f;
    f.start();
    ui::TerminationHandler handler(*f.window);
    const fs::path moved = f.folder("moved");
    f.show_in(f.window->tab(), moved);
    f.window->autosave().stop();
    ::kill(::getpid(), SIGTERM);
    REQUIRE(wait_for([&] { return !f.window->isVisible(); }));
    CHECK(Session::load(f.session_file)->get("left.tab.0") == moved.string());
}
#endif

// ---- review fixes ----

namespace {

/// Two tabs on the right side (dual mode), the right side active with the focus in its list.
void right_side_with_two_tabs(Fixture& f) {
    f.start();
    f.window->set_dual(true);
    f.right().new_tab(f.folder("r1"), false);
    f.right().new_tab(f.folder("r2"), true);
    f.wait_idle();
    f.window->set_active_side(&f.right());
    f.right().active_tab()->focus_table();
    f.focus_list();
    REQUIRE(&f.window->active_side() == &f.right());
}

void check_right_still_active(Fixture& f, int tabs_left) {
    f.wait_idle();
    CHECK(f.right().tab_count() == tabs_left);
    CHECK(&f.window->active_side() == &f.right());
    CHECK(f.right().active_tab()->table()->hasFocus());
}

}  // namespace

TEST_CASE("closing a tab with Ctrl+W keeps the side active and the focus in its new tab's list",
          "[ui][qt][tabs][dual]") {
    testing::qt_app();
    Fixture f;
    right_side_with_two_tabs(f);
    const int before = f.right().tab_count();
    f.key(Qt::Key_W, Qt::ControlModifier);
    check_right_still_active(f, before - 1);
    f.key(Qt::Key_W, Qt::ControlModifier);  // closes again: still on the right
    check_right_still_active(f, before - 2);
}

TEST_CASE("closing a tab with its x button keeps the side active", "[ui][qt][tabs][dual]") {
    testing::qt_app();
    Fixture f;
    right_side_with_two_tabs(f);
    const int before = f.right().tab_count();
    QTabBar* bar = f.right().tab_bar();
    QWidget* x = bar->tabButton(bar->currentIndex(), QTabBar::RightSide);
    REQUIRE(x != nullptr);
    QTest::mouseClick(x, Qt::LeftButton);
    check_right_still_active(f, before - 1);
}

TEST_CASE("closing a tab from the tab menu keeps the side active", "[ui][qt][tabs][dual]") {
    testing::qt_app();
    Fixture f;
    right_side_with_two_tabs(f);
    const int before = f.right().tab_count();
    const auto menu = f.right().tab_menu(f.right().active_tab());
    for (QAction* a : menu->actions()) {
        if (a->text() == QStringLiteral("Close tab")) {
            a->trigger();
        }
    }
    check_right_still_active(f, before - 1);
}

TEST_CASE("closing a tab whose listing is stuck returns at once and nothing touches the deleted tab",
          "[ui][qt][tabs]") {
    testing::qt_app();
    Fixture f;
    f.start();
    const fs::path slow = f.folder("slow");
    std::mutex mutex;
    std::condition_variable cv;
    bool reached = false;
    bool release = false;
    // a listing that ignores the stop request, like a thread in a kernel call on a dead mount
    ui::FileTab::set_after_listing([&](const fs::path& dir, std::stop_token) {
        if (dir == slow) {
            std::unique_lock lock(mutex);
            reached = true;
            cv.notify_all();
            cv.wait(lock, [&] { return release; });
        }
    });
    struct Reset {
        std::function<void()> fn;
        ~Reset() { fn(); }
    } reset{[&] {
        {
            const std::lock_guard lock(mutex);
            release = true;
        }
        cv.notify_all();
        ui::FileTab::set_after_listing(nullptr);
    }};

    ui::FileTab* stuck = f.left().new_tab(slow, true);
    {
        std::unique_lock lock(mutex);
        REQUIRE(cv.wait_for(lock, std::chrono::seconds(10), [&] { return reached; }));
    }
    QElapsedTimer timer;
    timer.start();
    f.left().close_tab(stuck);
    CHECK(timer.elapsed() < 500);  // it used to wait 2 s per stuck job
    CHECK(f.left().tab_count() == 1);

    {
        const std::lock_guard lock(mutex);
        release = true;
    }
    cv.notify_all();
    wait_for([] { return false; }, 300);  // the finished job must not call back into the deleted tab (ASan)
    f.wait_idle();
    CHECK(f.left().tab_count() == 1);
}

TEST_CASE("the session ending question only saves; quitting stops the operations", "[ui][qt][session][ops]") {
    testing::qt_app();
    Fixture f;
    const fs::path from = f.folder("from");
    const fs::path to = f.folder("to");
    testing::write_file(from / "a.txt", "new");
    testing::write_file(to / "a.txt", "old");
    f.start();
    const ops::Handle h = f.window->run_operation(ops::Kind::Copy, {from / "a.txt"}, to);
    REQUIRE(wait_for([&] {
        auto* pw = f.window->operations().progress_window();
        return pw != nullptr && pw->is_asking(f.window->operations().row_id(h));
    }));
    f.window->end_session();  // the logoff may still be vetoed
    wait_for([] { return false; }, 100);
    CHECK_FALSE(h.is_done());
    CHECK(f.window->operations_running());
    QMetaObject::invokeMethod(QCoreApplication::instance(), "aboutToQuit", Qt::DirectConnection);  // it was not: quit
    REQUIRE(wait_for([&] { return h.is_done(); }));
    CHECK(h.state() == ops::State::Cancelled);
}

namespace {
/// An operation that ignores the stop request until released (a thread in a kernel read).
struct StuckCopy {
    std::mutex mutex;
    std::condition_variable cv;
    bool release = false;
    std::atomic<bool> asked{false};  // the copy is in its conflict question: a cancel can't stop it any more
    ~StuckCopy() { open(); }
    void open() {
        {
            const std::lock_guard lock(mutex);
            release = true;
        }
        cv.notify_all();
    }
};
}  // namespace

TEST_CASE("SIGTERM during the quit question closes it and stays bounded by the terminate timeout",
          "[ui][qt][session][ops]") {
    testing::qt_app();
    Fixture f;
    const fs::path from = f.folder("from");
    const fs::path to = f.folder("to");
    testing::write_file(from / "a.txt", "new");
    testing::write_file(to / "a.txt", "old");
    f.start();
    f.window->set_quit_timeout(std::chrono::seconds(60));
    f.window->set_terminate_timeout(std::chrono::milliseconds(300));
    StuckCopy stuck;
    auto handler = std::make_shared<ops::FunctionConflictHandler>([&](const fs::path&, const fs::path&) {
        std::unique_lock lock(stuck.mutex);
        stuck.cv.wait(lock, [&] { return stuck.release; });
        return ops::Decision{ops::Resolution::Cancel, false};
    });
    ops::FileOperation op(ops::Kind::Copy, {from / "a.txt"}, to, handler);
    f.window->operations().start(op, nullptr);
    REQUIRE(wait_for([&] { return f.window->operations_running(); }));

    SECTION("while the question is open") {
        f.window->close();
        REQUIRE(wait_for([] { return Fixture::dialog() != nullptr; }));
        f.window->terminate();
        REQUIRE(wait_for([] { return Fixture::dialog() == nullptr; }));
        REQUIRE(wait_for([&] { return !f.window->isVisible(); }, 5000));
        CHECK(f.window->operations_abandoned());
    }
    SECTION("while Stop and quit already waits") {
        f.window->close();
        Fixture::click(QStringLiteral("Stop and quit"));
        wait_for([] { return false; }, 100);
        REQUIRE(f.window->isVisible());
        f.window->terminate();  // re-arms the wait with the short bound instead of being ignored
        REQUIRE(wait_for([&] { return !f.window->isVisible(); }, 5000));
        CHECK(f.window->operations_abandoned());
    }
    f.window->prepare_abandon();
    stuck.open();
    wait_for([] { return false; }, 200);
}

TEST_CASE("finished F5/F6 target checks are not kept", "[ui][qt][dual]") {
    testing::qt_app();
    Fixture f;
    const fs::path from = f.folder("from");
    const fs::path to = f.folder("to");
    for (const char* n : {"a.txt", "b.txt", "c.txt"}) {
        testing::write_file(from / n, "x");
    }
    f.start();
    f.window->set_dual(true);
    f.show_in(f.left().active_tab(), from);
    f.show_in(f.right().active_tab(), to);
    for (const char* n : {"a.txt", "b.txt", "c.txt"}) {
        f.left().active_tab()->table()->restore_selection({from / n}, true);
        f.focus_list();
        f.window->left().active_tab()->focus_table();
        f.key(Qt::Key_F5);
        Fixture::click(QStringLiteral("OK"));
        REQUIRE(wait_for([&] { return fs::exists(to / n); }));
        f.wait_idle();
        wait_for([&] { return Fixture::dialog() == nullptr; });
    }
    CHECK(f.window->target_checks() <= 1);
}

// ---- review fixes, round 2 ----

TEST_CASE("a navigation job stuck before its existence checks never reads the closed tab", "[ui][qt][tabs]") {
    testing::qt_app();
    Fixture f;
    f.start();
    const fs::path slow = f.folder("slow");
    std::mutex mutex;
    std::condition_variable cv;
    bool reached = false;
    bool release = false;
    // the job hangs in its first filesystem call (a dead mount): before the nearest-folder walk and the watch
    ui::FileTab::set_before_checks([&](const fs::path& dir, std::stop_token) {
        if (dir == slow) {
            std::unique_lock lock(mutex);
            reached = true;
            cv.notify_all();
            cv.wait(lock, [&] { return release; });
        }
    });
    struct Reset {
        std::function<void()> fn;
        ~Reset() { fn(); }
    } reset{[&] {
        {
            const std::lock_guard lock(mutex);
            release = true;
        }
        cv.notify_all();
        ui::FileTab::set_before_checks(nullptr);
    }};

    ui::FileTab* stuck = f.left().new_tab(slow, true);
    {
        std::unique_lock lock(mutex);
        REQUIRE(cv.wait_for(lock, std::chrono::seconds(10), [&] { return reached; }));
    }
    f.left().close_tab(stuck);  // deletes the tab while its job is still stuck
    {
        const std::lock_guard lock(mutex);
        release = true;
    }
    cv.notify_all();
    wait_for([] { return false; }, 300);  // the job goes on: it must not touch the freed tab (ASan)
    f.wait_idle();
    CHECK(f.left().tab_count() == 1);
}

TEST_CASE("a navigation job that reaches its watch after the watcher is gone registers nothing", "[ui][qt][tabs]") {
    // PLAT-2: at exit the watcher is destroyed before the jobs end; a job still in a slow stat then called into it
    testing::qt_app();
    Fixture f;
    f.start();
    const fs::path slow = f.folder("slow-exit");
    const platform::WatchRegistrar probe = f.window->services().watcher.registrar();
    std::mutex mutex;
    std::condition_variable cv;
    bool reached = false;
    std::atomic<bool> gone_seen{false};
    // the job hangs in its first filesystem call until the window's watcher is destroyed (the exit order)
    ui::FileTab::set_before_checks([&](const fs::path& dir, std::stop_token) {
        if (dir != slow) {
            return;
        }
        {
            const std::lock_guard lock(mutex);
            reached = true;
        }
        cv.notify_all();
        for (int i = 0; i < 1000 && probe.alive(); ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        gone_seen = !probe.alive();
    });
    struct Reset {
        ~Reset() { ui::FileTab::set_before_checks(nullptr); }
    } reset;

    f.left().new_tab(slow, true);
    {
        std::unique_lock lock(mutex);
        REQUIRE(cv.wait_for(lock, std::chrono::seconds(10), [&] { return reached; }));
    }
    f.window.reset();  // ~Services: the watcher goes, then ~Jobs waits for the job, which goes on to its watch (ASan)
    CHECK(gone_seen);
}

namespace {
struct StuckWindow {
    Fixture f;
    StuckCopy stuck;
    StuckWindow() {
        const fs::path from = f.folder("from");
        const fs::path to = f.folder("to");
        testing::write_file(from / "a.txt", "new");
        testing::write_file(to / "a.txt", "old");
        f.start();
        auto handler = std::make_shared<ops::FunctionConflictHandler>([this](const fs::path&, const fs::path&) {
            stuck.asked = true;
            std::unique_lock lock(stuck.mutex);
            stuck.cv.wait(lock, [&] { return stuck.release; });
            return ops::Decision{ops::Resolution::Cancel, false};
        });
        op = std::make_unique<ops::FileOperation>(ops::Kind::Copy, std::vector<fs::path>{from / "a.txt"}, to, handler);
        f.window->operations().start(*op, nullptr);
        // running is not enough: a cancel that arrives before the question stops the copy cleanly (seen under load)
        REQUIRE(wait_for([&] { return f.window->operations_running() && stuck.asked.load(); }));
    }
    ~StuckWindow() {
        f.window->prepare_abandon();
        stuck.open();
        wait_for([] { return false; }, 200);
    }
    std::unique_ptr<ops::FileOperation> op;
};
}  // namespace

TEST_CASE("quitting does not wait again for operations that already ignored the cancel", "[ui][qt][session][ops]") {
    testing::qt_app();
    StuckWindow w;
    w.f.window->set_terminate_timeout(std::chrono::milliseconds(1000));
    w.f.window->terminate();
    REQUIRE(wait_for([&] { return !w.f.window->isVisible(); }, 5000));
    REQUIRE(w.f.window->operations_abandoned());
    QElapsedTimer timer;
    timer.start();
    QMetaObject::invokeMethod(QCoreApplication::instance(), "aboutToQuit", Qt::DirectConnection);
    CHECK(timer.elapsed() < 300);  // it used to block another full terminate timeout
}

TEST_CASE("repeated termination signals keep the first deadline", "[ui][qt][session][ops]") {
    testing::qt_app();
    StuckWindow w;
    w.f.window->set_terminate_timeout(std::chrono::milliseconds(1500));
    QElapsedTimer timer;
    timer.start();
    w.f.window->terminate();
    wait_for([] { return false; }, 800);
    w.f.window->terminate();  // a second signal must not push the bound out to 800 + 1500 ms
    REQUIRE(wait_for([&] { return !w.f.window->isVisible(); }, 5000));
    CHECK(timer.elapsed() < 2000);
    CHECK(w.f.window->operations_abandoned());
}

// ---- names that look like markup (UIA-5) ----

namespace {

/// Opening a file fails, once the test lets it go on.
class FailingLauncher final : public platform::Launcher {
public:
    std::string start(const std::vector<std::string>&, const fs::path&) override { return "not in tests"; }
    platform::ProcessResult run(const std::vector<std::string>&, std::chrono::milliseconds) override { return {}; }
    std::string open_file(const fs::path&) override {
        std::unique_lock lock(mutex_);
        changed_.wait(lock, [&] { return released_; });
        return "no application for <i>it</i>";
    }
    void release() {
        const std::lock_guard lock(mutex_);
        released_ = true;
        changed_.notify_all();
    }

private:
    std::mutex mutex_;
    std::condition_variable changed_;
    bool released_ = false;
};

}  // namespace

TEST_CASE("a name that looks like markup shows as it is in the tab's tooltip and the status line", "[ui][qt][tabs]") {
#ifdef _WIN32
    SKIP("Windows names can't contain < or >");
#endif
    testing::qt_app();
    Fixture f;
    f.start();
    const fs::path odd = f.folder("<b>x</b>");
    ui::FileTab* t = f.left().new_tab(odd, true);
    f.show_in(t, odd);
    const int i = f.left().tab_widget()->indexOf(t);
    CHECK(testing::tooltip_shows(f.left().tab_widget()->tabToolTip(i)).toStdString() == odd.string());

    t->set_status_note(QStringLiteral("Cannot open <b>x</b>"));
    CHECK(t->status()->textFormat() == Qt::PlainText);
    CHECK(t->status()->text() == QStringLiteral("Cannot open <b>x</b>"));
}

TEST_CASE("an error opening a file shows in the tab it was opened from, not the one active by then",
          "[ui][qt][tabs]") {
    testing::qt_app();
    Fixture f;
    f.start();
    const fs::path dir = f.folder("files");
    {
        std::ofstream(dir / "doc.txt") << "x";
    }
    FailingLauncher launcher;
    f.window->services().shell.set_launcher(launcher);
    platform::Shell::set_no_launch(false);
    ui::FileTab* from = f.left().active_tab();
    f.show_in(from, dir);
    from->select_all();  // the only file
    f.window->open_selection();
    ui::FileTab* other = f.left().new_tab(f.folder("other"), true);
    f.show_in(other, f.tmp.path() / "other");
    REQUIRE(f.left().active_tab() == other);
    launcher.release();
    const bool shown = wait_for([&] { return from->status_text().startsWith(QStringLiteral("Cannot open")); });
    platform::Shell::set_no_launch(std::nullopt);
    REQUIRE(shown);
    CHECK(from->status_text() == QStringLiteral("Cannot open doc.txt: no application for <i>it</i>"));
    CHECK_FALSE(other->status_text().startsWith(QStringLiteral("Cannot open")));
}

// ---- the tree when the tab's folder goes (UIA-1) ----

TEST_CASE("when the tab's folder is removed, the tree's reload leaves the tab at the parent, not a sibling",
          "[ui][qt][tree]") {
    testing::qt_app();
    Fixture f;
    const fs::path parent = f.folder("p");
    for (const char* name : {"a", "x", "y"}) {
        fs::create_directories(parent / name);
    }
    f.start();
    ui::FileTab* t = f.left().active_tab();
    ui::FolderTree& tree = f.left().tree();
    f.show_in(t, parent / "x");
    f.wait_idle();
    REQUIRE(wait_for([&] { return tree.selected_node() != nullptr && tree.selected_node()->path == parent / "x"; }));

    std::vector<fs::path> visited;
    QObject::connect(&tree, &ui::FolderTree::navigate_requested, &tree,
                     [&](const fs::path& p) { visited.push_back(p); });
    fs::remove(parent / "x");
    tree.refresh_dir(parent);  // the tree's reload (its watch would do the same) drops the selected row
    REQUIRE(wait_for([&] { return !t->navigating() && t->current_dir() == parent; }));
    f.wait_idle();
    CHECK(t->current_dir() == parent);
    CHECK(visited.empty());  // the row's removal is no pick of the user's
}
