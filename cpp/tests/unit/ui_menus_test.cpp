// Context menus (M9): the rules of the menu model, and the window's menus on a real folder. The scenarios
// in spec/features/ui/context_menus.feature drive the same code; these pin the rules and the regressions.
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QLabel>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QLineEdit>
#include <QMenu>
#include <QPushButton>
#include <QTest>
#include <catch2/catch_test_macros.hpp>
#include <condition_variable>
#include <fstream>
#include <mutex>

#include "core/session.h"
#include "qt_app.h"
#include "temp_dir.h"
#include "ui/context_menu.h"
#include "ui/explorer_side.h"
#include "ui/main_window.h"
#include "platform/shell.h"
#include "ui/menu_model.h"

using namespace fileem;
using fileem::testing::TempDir;
namespace fs = std::filesystem;
namespace menu = fileem::ui::menu;

namespace {

bool wait_for(const std::function<bool()>& done, int timeout_ms = 10000) {
    QElapsedTimer t;
    t.start();
    while (!done() && t.elapsed() < timeout_ms) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    }
    return done();
}

bool offers(const menu::Items& items, const std::string& path) {
    return menu::find(items, path) != nullptr;
}

bool enabled(const menu::Items& items, const std::string& path) {
    const menu::Item* i = menu::find(items, path);
    return i != nullptr && i->enabled;
}

menu::Environment env() {
    menu::Environment e;
    e.can_paste = true;
    return e;
}

const fs::path kDir = fs::path("/x");

}  // namespace

// ---- the model ----

TEST_CASE("a file's menu offers the file commands, extraction only for one zip", "[menu]") {
    const auto file = menu::file_menu({{kDir / "a.txt", false}}, kDir, env());
    for (const char* l : {"Open", "Open in terminal", "Show in file manager", "Cut", "Copy", "Paste", "Duplicate",
                          "Compress to ZIP", "Rename", "Move to Trash", "Delete permanently", "Copy path",
                          "Properties", "Copy to other side", "Move to other side"}) {
        CHECK(offers(file, l));
    }
    CHECK_FALSE(offers(file, "Extract here"));
    CHECK_FALSE(offers(file, "Open in new tab"));
    CHECK_FALSE(offers(file, "Add to bookmarks"));

    const auto zip = menu::file_menu({{kDir / "Pack.ZIP", false}}, kDir, env());
    CHECK(offers(zip, "Extract here"));
    CHECK(offers(zip, "Extract to folder"));
    const auto two = menu::file_menu({{kDir / "a.zip", false}, {kDir / "b.zip", false}}, kDir, env());
    CHECK_FALSE(offers(two, "Extract here"));
    CHECK_FALSE(enabled(two, "Rename"));
    CHECK(offers(two, "Rename"));
    const auto folder_named_zip = menu::file_menu({{kDir / "dir.zip", true}}, kDir, env());
    CHECK_FALSE(offers(folder_named_zip, "Extract here"));
}

TEST_CASE("7z and rar archives offer extraction too (C++ only)", "[menu]") {
    for (const char* name : {"Photos.7z", "film.RAR", "film.part2.rar", "film.r00"}) {  // .r00: an old-style volume
        INFO(name);
        const auto menu = menu::file_menu({{kDir / name, false}}, kDir, env());
        CHECK(offers(menu, "Extract here"));
        CHECK(offers(menu, "Extract to folder"));
    }
    for (const char* name : {"a.tar.gz", "a.z01", "notes.7z.txt"}) {  // .z01: a split ZIP's volume
        INFO(name);
        CHECK_FALSE(offers(menu::file_menu({{kDir / name, false}}, kDir, env()), "Extract here"));
    }
    CHECK_FALSE(offers(menu::file_menu({{kDir / "dir.7z", true}}, kDir, env()), "Extract here"));
}

TEST_CASE("a folder's menu opens tabs and takes a paste, the second side switches Copy and Move", "[menu]") {
    menu::Environment e = env();
    auto folder = menu::file_menu({{kDir / "sub", true}}, kDir, e);
    for (const char* l : {"Open in new tab", "Open in other side", "Paste into folder", "Add to bookmarks",
                          "Search in folder"}) {
        CHECK(offers(folder, l));
    }
    CHECK_FALSE(enabled(folder, "Copy to other side"));
    CHECK(enabled(folder, "Search in folder"));
    e.dual = true;
    e.bookmarked = true;
    e.can_paste = false;
    folder = menu::file_menu({{kDir / "sub", true}}, kDir, e);
    CHECK(enabled(folder, "Copy to other side"));
    CHECK(enabled(folder, "Move to other side"));
    CHECK_FALSE(offers(folder, "Paste into folder"));  // nothing to paste: Java leaves the item out
    CHECK_FALSE(offers(menu::file_menu({{kDir / "a.txt", false}}, kDir, e), "Paste"));
    CHECK(offers(folder, "Remove from bookmarks"));
    CHECK_FALSE(offers(folder, "Add to bookmarks"));
}

TEST_CASE("the empty-space and tree menus keep Paste as a disabled item", "[menu]") {
    menu::Environment e = env();
    e.can_paste = false;
    CHECK(offers(menu::background_menu(kDir, {}, e), "Paste"));
    CHECK_FALSE(enabled(menu::background_menu(kDir, {}, e), "Paste"));
    const auto tree = menu::tree_menu({menu::TreeKind::Folder, kDir / "d"}, e);
    CHECK(offers(tree, "Paste into folder"));
    CHECK_FALSE(enabled(tree, "Paste into folder"));
}

TEST_CASE("without a Trash only the permanent delete is offered", "[menu]") {
    menu::Environment e = env();
    e.trash = false;
    CHECK_FALSE(offers(menu::file_menu({{kDir / "a", false}}, kDir, e), "Move to Trash"));
    CHECK(offers(menu::file_menu({{kDir / "a", false}}, kDir, e), "Delete permanently"));
    CHECK_FALSE(offers(menu::tree_menu({menu::TreeKind::Folder, kDir / "a"}, e), "Move to Trash"));
}

TEST_CASE("tree menus: shortcuts and drives never offer cut, rename, delete or duplicate", "[menu]") {
    const std::vector<std::string> forbidden = {"Cut", "Rename", "Move to Trash", "Delete permanently", "Duplicate"};
    const auto plain = menu::tree_menu({menu::TreeKind::Folder, kDir / "dir"}, env());
    for (const char* l : {"Open in new tab", "Cut", "Copy", "Paste into folder", "Rename", "Move to Trash",
                          "Delete permanently", "Duplicate", "Compress to ZIP", "Add to bookmarks"}) {
        CHECK(offers(plain, l));
    }
    for (menu::TreeKind kind : {menu::TreeKind::Quick, menu::TreeKind::Bookmark}) {
        const auto shortcut = menu::tree_menu({kind, kDir / "home"}, env());
        CHECK(offers(shortcut, "Copy"));
        CHECK(offers(shortcut, "Paste into folder"));
        CHECK(offers(shortcut, "Compress to ZIP"));
        for (const std::string& l : forbidden) {
            CHECK_FALSE(offers(shortcut, l));
        }
    }
    const auto drive = menu::tree_menu({menu::TreeKind::Volume, kDir}, env());
    for (const std::string& l : forbidden) {
        CHECK_FALSE(offers(drive, l));
    }
    CHECK_FALSE(offers(drive, "Copy"));
    CHECK_FALSE(offers(drive, "Compress to ZIP"));
    CHECK_FALSE(offers(drive, "Eject"));
    menu::TreeTarget stick{menu::TreeKind::Volume, kDir / "stick", true};
    CHECK(enabled(menu::tree_menu(stick, env()), "Eject"));
    stick.ejecting = true;  // no second eject of the same drive meanwhile
    CHECK(offers(menu::tree_menu(stick, env()), "Eject"));
    CHECK_FALSE(enabled(menu::tree_menu(stick, env()), "Eject"));
    CHECK(menu::labels(menu::bookmarks_header_menu()) == std::vector<std::string>{"Manage bookmarks…"});
}

TEST_CASE("a bookmark's menu moves and removes it; the ends can't move further", "[menu]") {
    menu::TreeTarget t{menu::TreeKind::Bookmark, kDir / "b"};
    t.first_bookmark = true;
    auto items = menu::tree_menu(t, env());
    CHECK(offers(items, "Rename bookmark"));
    CHECK(offers(items, "Remove bookmark"));
    CHECK_FALSE(enabled(items, "Move up"));
    CHECK(enabled(items, "Move down"));
    CHECK_FALSE(offers(items, "Add to bookmarks"));
}

TEST_CASE("the empty-space menu: Sort by marks the sort, labels compare without ellipses", "[menu]") {
    menu::BackgroundState st;
    st.sort_id = "size";
    st.ascending = false;
    st.show_hidden = true;
    const auto items = menu::background_menu(kDir, st, env());
    for (const char* l : {"Paste", "Show hidden files", "Refresh", "Sort by", "View", "New", "New > Folder",
                          "New > Text file", "Open in terminal", "Open in file manager", "Copy path", "Properties",
                          "Search in folder"}) {
        CHECK(offers(items, l));
    }
    CHECK(menu::find(items, "Sort by > Size")->checked);
    CHECK_FALSE(menu::find(items, "Sort by > Name")->checked);
    CHECK(menu::find(items, "Sort by > Descending")->checked);
    CHECK(menu::find(items, "Show hidden files")->checked);
    CHECK_FALSE(offers(items, "Sort by > Accessed"));  // only the columns the sort knows
    CHECK(menu::plain("Search in folder…") == "Search in folder");
    CHECK(menu::plain("Rename") == "Rename");
    // without a folder (nothing shown yet) New is disabled and the folder commands are gone
    const auto none = menu::background_menu({}, st, env());
    CHECK_FALSE(enabled(none, "New"));
    CHECK_FALSE(offers(none, "Copy path"));
}

TEST_CASE("Run command is offered for a selection, a folder's empty space and the tree (C++ only)", "[menu]") {
    CHECK(offers(menu::file_menu({{kDir / "a.txt", false}, {kDir / "b", true}}, kDir, env()), "Run command…"));
    CHECK(offers(menu::background_menu(kDir, {}, env()), "Run command…"));
    CHECK_FALSE(offers(menu::background_menu({}, {}, env()), "Run command…"));  // no folder shown yet
    CHECK(offers(menu::tree_menu({menu::TreeKind::Folder, kDir / "d"}, env()), "Run command…"));
    CHECK(menu::icon_for("run-command") == "mdi2p-play");
}

// ---- the window ----

namespace {

struct Fixture {
    TempDir tmp;
    std::unique_ptr<ui::MainWindow> window;

    Fixture() {
        fs::create_directories(tmp.path() / "home");
        fs::create_directories(tmp.path() / "config");
        qputenv("HOME", QByteArray::fromStdString((tmp.path() / "home").string()));
        qputenv("USERPROFILE", QByteArray::fromStdString((tmp.path() / "home").string()));
        qputenv("FILEEM_CONFIG_DIR", QByteArray::fromStdString((tmp.path() / "config").string()));
        qputenv("FILEEM_NO_LAUNCH", "1");
    }
    void file(const std::string& rel, const std::string& text = "x") {
        fs::create_directories((tmp.path() / rel).parent_path());
        std::ofstream(tmp.path() / rel, std::ios::binary) << text;
    }
    void start() {
        window = std::make_unique<ui::MainWindow>(Session::load(tmp.path() / "config" / "session.properties"));
        window->show();
        window->activateWindow();
        idle();
    }
    void idle() {
        wait_for([&] { return !window->busy(); });
        for (int i = 0; i < 3; ++i) {
            QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        }
    }
    void show(ui::FileTab* tab, const fs::path& dir) {
        tab->navigate_to(dir);
        REQUIRE(wait_for([&] { return tab->current_dir() == dir && !tab->navigating(); }));
        idle();
    }
    void select(std::initializer_list<const char*> names) {
        std::vector<fs::path> paths;
        for (const char* n : names) {
            paths.push_back(window->tab()->current_dir() / n);
        }
        window->tab()->table()->restore_selection(paths, true);
    }
    std::vector<std::string> selected() {
        std::vector<std::string> out;
        for (const FileEntry& e : window->tab()->selected_entries()) {
            out.push_back(e.name());
        }
        return out;
    }
    /// The rendered menu for the tab's current selection; `label` is triggered.
    void choose(const std::string& label) {
        QMenu* m = window->build_file_menu(window->tab());
        QAction* a = ui::find_action(m, label);
        REQUIRE(a != nullptr);
        REQUIRE(a->isEnabled());
        a->trigger();
        m->close();
        idle();
    }
    static QDialog* dialog() {
        for (QWidget* w : QApplication::topLevelWidgets()) {
            auto* d = qobject_cast<QDialog*>(w);
            if (d != nullptr && d->isVisible() && d->objectName() == QStringLiteral("dialog")) {
                return d;
            }
        }
        return nullptr;
    }
    static void answer(const QString& text) {
        REQUIRE(wait_for([] { return dialog() != nullptr; }));
        dialog()->findChild<QLineEdit*>(QStringLiteral("dialog-editor"))->setText(text);
        for (QPushButton* b : dialog()->findChildren<QPushButton*>()) {
            if (b->text() == QStringLiteral("OK")) {
                b->click();
                return;
            }
        }
        FAIL("no OK button");
    }
};

QPoint row_point(ui::FileTable* t, const fs::path& path) {
    const int row = t->list_model().row_of(path);
    REQUIRE(row >= 0);
    const QRect r = t->visualRect(t->list_model().index(row, 0));
    return QPoint(r.left() + 40, r.center().y());
}

}  // namespace

TEST_CASE("a right click keeps a selection it hits, replaces one it misses, clears on empty space", "[menu][ui]") {
    testing::qt_app();
    Fixture f;
    for (const char* n : {"a.txt", "b.txt", "c.txt"}) {
        f.file(n);
    }
    f.start();
    f.show(f.window->tab(), f.tmp.path());
    ui::FileTable* t = f.window->tab()->table();
    f.select({"a.txt", "b.txt"});
    t->right_press(row_point(t, f.tmp.path() / "b.txt"));
    CHECK(f.selected() == std::vector<std::string>{"a.txt", "b.txt"});
    t->right_press(row_point(t, f.tmp.path() / "c.txt"));
    CHECK(f.selected() == std::vector<std::string>{"c.txt"});
    t->right_press(QPoint(t->viewport()->width() / 2, t->viewport()->height() - 3));
    CHECK(f.selected().empty());
}

TEST_CASE("the menu key and Shift+F10 open the menu of the focused row", "[menu][ui]") {
    testing::qt_app();
    Fixture f;
    f.file("a.txt");
    f.start();
    f.show(f.window->tab(), f.tmp.path());
    ui::FileTable* t = f.window->tab()->table();
    f.file("b.txt");
    f.window->refresh_active();
    f.idle();
    f.select({"b.txt"});  // not the first row: a menu popped up at the top would pass otherwise
    t->setFocus();
    for (auto [key, mods] : {std::pair{Qt::Key_Menu, Qt::KeyboardModifiers{}},
                             std::pair{Qt::Key_F10, Qt::KeyboardModifiers{Qt::ShiftModifier}}}) {
        QTest::keyClick(f.window->windowHandle(), key, mods);
        REQUIRE(wait_for([&] { return t->context_menu() != nullptr && t->context_menu()->isVisible(); }));
        CHECK(ui::find_action(t->context_menu(), "Rename") != nullptr);
        const QPoint want = t->viewport()->mapToGlobal(t->focused_row_point());
        CHECK(t->context_menu()->pos() == want);
        CHECK(want.y() > t->viewport()->mapToGlobal(QPoint(0, 0)).y() + 5);  // below the first row's centre
        t->context_menu()->close();
        wait_for([&] { return t->context_menu() == nullptr; });
    }
}

TEST_CASE("every menu request is built from the selection of that moment", "[menu][ui]") {
    testing::qt_app();
    Fixture f;
    f.file("a.txt");
    fs::create_directories(f.tmp.path() / "sub");
    f.start();
    f.show(f.window->tab(), f.tmp.path());
    f.select({"a.txt"});
    QMenu* first = f.window->build_file_menu(f.window->tab());
    CHECK(ui::find_action(first, "Open in new tab") == nullptr);
    first->close();
    f.select({"sub"});
    QMenu* second = f.window->build_file_menu(f.window->tab());
    CHECK(ui::find_action(second, "Open in new tab") != nullptr);
    second->close();
    f.window->tab()->table()->clearSelection();
    QMenu* third = f.window->build_file_menu(f.window->tab());
    CHECK(ui::find_action(third, "Sort by > Size") != nullptr);  // the folder's own menu
    third->close();
    f.select({"a.txt"});
    QMenu* shown = f.window->build_file_menu(f.window->tab());
    CHECK(ui::find_action(shown, "Show in " + platform::Shell::file_manager_name()) != nullptr);
    shown->close();
}

TEST_CASE("menu items show names literally: an ampersand is doubled for Qt and read back as it is", "[menu][ui]") {
    testing::qt_app();
    menu::Items items;
    menu::Item item;
    item.id = "x";
    item.label = "R&D_2019.txt";
    item.hint = "F2";
    items.push_back(item);
    QMenu* m = ui::render_menu(nullptr, items, [](const std::string&) {});
    REQUIRE(m->actions().size() == 1);
    CHECK(m->actions()[0]->text().startsWith(QStringLiteral("R&&D_2019.txt")));
    CHECK(ui::action_label(m->actions()[0]) == "R&D_2019.txt");
    CHECK(ui::find_action(m, "R&D_2019.txt") == m->actions()[0]);
    delete m;
}

TEST_CASE("renaming a folder moves the tabs of both sides and the bookmarks", "[menu][ui]") {
    testing::qt_app();
    Fixture f;
    f.file("orig/inner/f.txt");
    f.start();
    f.window->set_dual(true);
    f.show(f.window->left().active_tab(), f.tmp.path() / "orig" / "inner");
    f.show(f.window->right().active_tab(), f.tmp.path() / "orig");
    f.window->bookmarks().add(f.tmp.path() / "orig" / "inner");
    // diagnostics for Windows, which refused this rename on the runner (one string: UNSCOPED_INFO only reaches the
    // next assertion, and f.show has some)
    std::string diag;
    const auto watched = [&](const char* when) {
        diag += when;
        for (const auto& d : f.window->services().watcher.watched_dirs()) {
            diag += " " + d.string();
        }
        diag += "\n";
    };
    const auto probe = [&](const char* when) {
        std::error_code ec;
        fs::rename(f.tmp.path() / "orig", f.tmp.path() / "probe", ec);
        diag += std::string(when) + ": " + (ec ? ec.message() : "ok") + "\n";
        if (!ec) {
            fs::rename(f.tmp.path() / "probe", f.tmp.path() / "orig", ec);
        }
    };
    watched("watched before:");
    f.window->rename(f.tmp.path() / "orig");
    Fixture::answer(QStringLiteral("renamed"));
    const fs::path moved = f.tmp.path() / "renamed";
    const bool followed = wait_for([&] {
        return f.window->left().active_tab()->current_dir() == moved / "inner" &&
               f.window->right().active_tab()->current_dir() == moved;
    });
    if (!followed) {
        for (QWidget* top : QApplication::topLevelWidgets()) {  // the error the rename showed, if any
            if (qobject_cast<QDialog*>(top) != nullptr && top->isVisible()) {
                for (const QLabel* l : top->findChildren<QLabel*>()) {
                    diag += "dialog: " + l->text().toStdString() + "\n";
                }
            }
        }
        watched("watched after:");
        for (const std::string& e : f.window->services().watcher.events()) {
            diag += "  " + e + "\n";
        }
        f.show(f.window->left().active_tab(), f.tmp.path());
        watched("left tab away:");
        probe("left tab away, rename");
        f.show(f.window->right().active_tab(), f.tmp.path());
        watched("both tabs away:");
        probe("both tabs away, rename");
    }
    INFO(diag);
    REQUIRE(followed);
    CHECK(f.window->bookmarks().contains(moved / "inner"));
    CHECK_FALSE(f.window->bookmarks().contains(f.tmp.path() / "orig" / "inner"));
}

TEST_CASE("compress and extract select what they made; duplicate copies next to the source", "[menu][ui]") {
    testing::qt_app();
    Fixture f;
    f.file("a.txt", "a");
    f.start();
    f.show(f.window->tab(), f.tmp.path());
    f.select({"a.txt"});
    f.choose("Duplicate");
    REQUIRE(wait_for([&] { return fs::exists(f.tmp.path() / "a - Copy.txt"); }));
    f.select({"a.txt", "a - Copy.txt"});
    f.choose("Compress to ZIP");
    REQUIRE(wait_for([&] { return f.selected() == std::vector<std::string>{"Archive.zip"}; }));
    f.choose("Extract here");
    REQUIRE(wait_for([&] { return f.selected() == std::vector<std::string>{"Archive"}; }));
    CHECK(fs::exists(f.tmp.path() / "Archive" / "a.txt"));
}

TEST_CASE("Copy path puts the paths on the clipboard as text; Ctrl+D toggles the bookmark", "[menu][ui]") {
    testing::qt_app();
    Fixture f;
    fs::create_directories(f.tmp.path() / "sub");
    f.start();
    f.show(f.window->tab(), f.tmp.path());
    f.select({"sub"});
    f.choose("Copy path");
    const auto formats = f.window->services().clipboard_backend->get();
    REQUIRE(formats.count(platform::clipboard::kText) == 1);
    CHECK(formats.at(platform::clipboard::kText) == (f.tmp.path() / "sub").string());

    f.window->left().tree().setFocus();  // Ctrl+D works wherever the focus is, as in Java
    QTest::keyClick(f.window->windowHandle(), Qt::Key_D, Qt::ControlModifier);
    QCoreApplication::processEvents();
    CHECK(f.window->bookmarks().contains(f.tmp.path()));
    QTest::keyClick(f.window->windowHandle(), Qt::Key_D, Qt::ControlModifier);
    QCoreApplication::processEvents();
    CHECK_FALSE(f.window->bookmarks().contains(f.tmp.path()));
}

TEST_CASE("the search results' menu has the list's commands and Open containing folder", "[menu][search]") {
    menu::Environment e = env();
    e.trash = true;
    const auto one = menu::search_result_menu(1, e);
    for (const char* l : {"Open", "Open containing folder", "Open in terminal", "Cut", "Copy", "Rename", "Move to Trash",
                          "Delete permanently", "Copy path", "Properties"}) {
        CHECK(offers(one, l));
    }
    CHECK(enabled(one, "Rename"));
    CHECK(menu::find(one, "Open")->is_default);
    for (const char* l : {"Paste", "Duplicate", "Compress to ZIP", "Open in new tab", "Search in folder"}) {
        CHECK_FALSE(offers(one, l));
    }
    CHECK_FALSE(enabled(menu::search_result_menu(2, e), "Rename"));  // one result at a time, like F2
    e.trash = false;
    CHECK_FALSE(offers(menu::search_result_menu(1, e), "Move to Trash"));  // only where a Trash is supported
    CHECK(offers(menu::search_result_menu(1, e), "Delete permanently"));
    CHECK(menu::search_result_menu(0, e).empty());  // nothing selected: no menu
}

// ---- New folder / Rename off the UI thread (UIA-2) ----

namespace {

/// Holds each job that passes it until the test allows one more (at most 10 s, so a mistake can't hang the run).
class Gate {
public:
    void pass() {
        std::unique_lock lock(mutex_);
        const int me = ++entered_;
        changed_.notify_all();
        changed_.wait_for(lock, std::chrono::seconds(10), [&] { return allowed_ >= me; });
    }
    bool entered(int n) {
        std::unique_lock lock(mutex_);
        return changed_.wait_for(lock, std::chrono::seconds(10), [&] { return entered_ >= n; });
    }
    void allow(int n = 1) {
        const std::lock_guard lock(mutex_);
        allowed_ += n;
        changed_.notify_all();
    }

private:
    std::mutex mutex_;
    std::condition_variable changed_;
    int entered_ = 0;
    int allowed_ = 0;
};

QString editor_text() {
    QDialog* d = Fixture::dialog();
    return d == nullptr ? QString() : d->findChild<QLineEdit*>(QStringLiteral("dialog-editor"))->text();
}

QString error_text() {
    QDialog* d = Fixture::dialog();
    const QLabel* l = d == nullptr ? nullptr : d->findChild<QLabel*>(QStringLiteral("dialog-error"));
    return l != nullptr && !l->isHidden() ? l->text() : QString();
}

}  // namespace

TEST_CASE("New folder and Rename look up, check and change names in jobs, not on the UI thread", "[menu][ui]") {
    testing::qt_app();
    Fixture f;
    f.file("d/old.txt");
    f.start();
    const fs::path d = f.tmp.path() / "d";
    f.show(f.window->tab(), d);
    Gate gate;
    Gate held;
    struct Unhook {
        ~Unhook() { ui::MainWindow::set_name_job_hook_for_tests(nullptr); }
    } unhook;  // also when a REQUIRE ends the test early: the hook must not outlive the gates
    ui::MainWindow::set_name_job_hook_for_tests([&](const fs::path&) { gate.pass(); });

    // the free name is looked up in a job: the dialog comes once it is back
    f.window->new_folder();
    CHECK(Fixture::dialog() == nullptr);
    REQUIRE(gate.entered(1));
    CHECK(f.window->busy());
    gate.allow();
    REQUIRE(wait_for([] { return Fixture::dialog() != nullptr; }));
    CHECK(editor_text() == QStringLiteral("New folder"));

    // OK returns while the job that checks and creates is held; the dialog waits for its answer
    Fixture::answer(QStringLiteral("made"));
    CHECK_FALSE(fs::exists(d / "made"));
    REQUIRE(gate.entered(2));
    CHECK(Fixture::dialog() != nullptr);
    gate.allow();
    REQUIRE(wait_for([&] { return fs::is_directory(d / "made") && Fixture::dialog() == nullptr; }));
    f.idle();
    CHECK(f.window->tab()->table()->list_model().row_of(d / "made") >= 0);

    // a name that is taken keeps the dialog open with the message
    gate.allow(100);
    f.window->new_folder();
    REQUIRE(wait_for([] { return Fixture::dialog() != nullptr; }));
    Fixture::answer(QStringLiteral("made"));
    REQUIRE(wait_for([] { return !error_text().isEmpty(); }));
    CHECK(error_text() == QStringLiteral("An item named \"made\" already exists."));
    REQUIRE(Fixture::dialog() != nullptr);
    Fixture::dialog()->reject();
    f.idle();

    // a rename: held in its job, then the file has its new name
    ui::MainWindow::set_name_job_hook_for_tests([&](const fs::path&) { held.pass(); });
    f.window->rename(d / "old.txt");
    Fixture::answer(QStringLiteral("new.txt"));
    CHECK(fs::exists(d / "old.txt"));
    REQUIRE(held.entered(1));
    CHECK(f.window->busy());
    held.allow();
    REQUIRE(wait_for([&] { return fs::exists(d / "new.txt") && !fs::exists(d / "old.txt"); }));
    f.idle();
    CHECK(Fixture::dialog() == nullptr);
}

TEST_CASE("Run command runs the typed line with the selection; the history and the terminal box are remembered (C++ only)",
          "[menu][ui]") {
    testing::qt_app();
    platform::Shell::set_no_launch(std::nullopt);  // FILEEM_NO_LAUNCH=1: requests are only recorded
    platform::Shell::clear_launched();
    Fixture f;
    f.file("a.txt");
    f.file("b c.txt");
    f.start();
    f.show(f.window->tab(), f.tmp.path());
    const std::string dir = f.tmp.path().string();

    f.select({"a.txt", "b c.txt"});
    f.choose("Run command…");
    REQUIRE(wait_for([] { return Fixture::dialog() != nullptr; }));
    QDialog* d = Fixture::dialog();
    auto* editor = d->findChild<QLineEdit*>(QStringLiteral("dialog-editor"));
    auto* terminal = d->findChild<QCheckBox*>(QStringLiteral("dialog-terminal"));
    REQUIRE(editor != nullptr);
    REQUIRE(terminal != nullptr);
    CHECK(editor->text().isEmpty());
    CHECK_FALSE(terminal->isChecked());
    CHECK(d->findChild<QLabel*>()->text().contains(QStringLiteral("The 2 selected items are passed as \"$@\"")));
    editor->setText(QStringLiteral("  wc -l "));
    terminal->setChecked(true);
    d->findChild<QPushButton*>(QStringLiteral("dialog-ok"))->click();
    f.idle();
    CHECK(platform::Shell::launched() ==
          std::vector<std::string>{"run " + dir + ": wc -l (a.txt, b c.txt) [terminal]"});
    CHECK(f.window->run_history().items() == std::vector<std::string>{"wc -l"});
    CHECK(f.window->services().session->get_bool("run.terminal", false));

    // the folder's own menu: no files; the dialog offers the last command and keeps the box; a blank line runs nothing
    f.window->tab()->table()->clearSelection();
    f.choose("Run command…");
    REQUIRE(wait_for([] { return Fixture::dialog() != nullptr; }));
    d = Fixture::dialog();
    auto* combo = d->findChild<QComboBox*>(QStringLiteral("dialog-command"));
    REQUIRE(combo != nullptr);
    REQUIRE(combo->count() == 1);
    CHECK(combo->itemText(0) == QStringLiteral("wc -l"));
    CHECK(d->findChild<QCheckBox*>(QStringLiteral("dialog-terminal"))->isChecked());
    d->findChild<QCheckBox*>(QStringLiteral("dialog-terminal"))->setChecked(false);
    d->findChild<QPushButton*>(QStringLiteral("dialog-ok"))->click();  // blank
    f.idle();
    CHECK(platform::Shell::launched().size() == 1);
    f.choose("Run command…");
    REQUIRE(wait_for([] { return Fixture::dialog() != nullptr; }));
    d = Fixture::dialog();
    d->findChild<QLineEdit*>(QStringLiteral("dialog-editor"))->setText(QStringLiteral("gimp"));
    d->findChild<QCheckBox*>(QStringLiteral("dialog-terminal"))->setChecked(false);
    d->findChild<QPushButton*>(QStringLiteral("dialog-ok"))->click();
    f.idle();
    CHECK(platform::Shell::launched().back() == "run " + dir + ": gimp");
    CHECK(f.window->run_history().items() == std::vector<std::string>{"gimp", "wc -l"});
    CHECK_FALSE(f.window->services().session->get_bool("run.terminal", true));
    platform::Shell::clear_launched();
}
