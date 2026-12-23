// Bookmarks and drives in the window (M14): what the scenarios of spec/features/ui/bookmarks_and_eject.feature don't
// reach: the Bookmarks section keeps its rows through renames, a removed bookmark never navigates, the header's menu,
// the Manage window's keys, missing folders and placeholder, and the main window taking the window along.
#include <QApplication>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QTest>
#include <catch2/catch_test_macros.hpp>
#include <thread>
#include <memory>
#include <chrono>
#include <atomic>
#include <fstream>

#include "core/fs_util.h"
#include "core/recent_files.h"
#include "core/session.h"
#include "platform/recent_system.h"
#include "ui/preview_window.h"
#include "platform/shell.h"
#include "qt_app.h"
#include "temp_dir.h"
#include "ui/bookmarks_window.h"
#include "ui/context_menu.h"
#include "ui/dialogs.h"
#include "ui/folder_tree.h"
#include "ui/main_window.h"

using namespace fileem;
using fileem::testing::TempDir;
namespace fs = std::filesystem;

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
        for (const char* name : {"a", "b", "c"}) {
            fs::create_directories(tmp.path() / name);
        }
        window = std::make_unique<ui::MainWindow>(Session::load(tmp.path() / "config" / "session.properties"));
        window->show();
        REQUIRE(wait_for([&] { return !window->busy(); }));
    }

    ui::FolderTree& tree() { return window->left().tree(); }
    ui::TreeModel& model() { return tree().tree_model(); }
    fs::path dir(const char* name) const { return tmp.path() / name; }
};

QDialog* open_dialog(QWidget* owner) {
    for (QDialog* d : owner->findChildren<QDialog*>(QStringLiteral("dialog"))) {
        if (d->isVisible()) {
            return d;
        }
    }
    return nullptr;
}

}  // namespace

TEST_CASE("the Bookmarks section comes and goes with the bookmarks and keeps its rows", "[bookmarks][ui]") {
    Fixture f;
    CHECK_FALSE(f.model().bookmarks_shown());
    f.window->bookmarks().add(f.dir("a"));
    REQUIRE(f.model().bookmarks_shown());
    CHECK(f.model().bookmarks_header()->row() == f.model().quick_header()->row() + 1);  // right below Quick access
    ui::TreeNode* row = f.model().bookmarks_header()->children[0].get();
    f.window->bookmarks().rename(f.dir("a"), "Alpha");
    CHECK(f.model().bookmarks_header()->children[0].get() == row);  // updated in place: expansion survives
    CHECK(row->label == "Alpha");
    f.window->bookmarks().remove(f.dir("a"));
    CHECK_FALSE(f.model().bookmarks_shown());
    f.window->bookmarks().add(f.dir("b"));
    CHECK(f.model().bookmarks_shown());
    CHECK(f.tree().isExpanded(f.model().index_of(f.model().bookmarks_header())));
}

TEST_CASE("removing the selected bookmark doesn't navigate the tab", "[bookmarks][ui]") {
    Fixture f;
    f.window->bookmarks().add(f.dir("a"));
    f.window->bookmarks().add(f.dir("b"));
    ui::TreeNode* a = f.model().bookmarks_header()->children[0].get();
    // the tree first shows the tab's folder: until the first drive list arrives it can't, and its reveal then (after
    // the click) would select the folder's own item in place of the clicked bookmark
    REQUIRE(wait_for([&] {
        const ui::TreeNode* sel = f.tree().selected_node();
        return !f.window->busy() && sel != nullptr && sel->path == f.window->tab()->current_dir();
    }));
    f.tree().scrollTo(f.model().index_of(a));
    QTest::qWait(20);  // laid out
    const QRect r = f.tree().visualRect(f.model().index_of(a));
    QTest::mouseClick(f.tree().viewport(), Qt::LeftButton, Qt::NoModifier, QPoint(r.left() + 12, r.center().y()));
    REQUIRE(wait_for([&] { return f.window->tab()->current_dir() == f.dir("a") && !f.window->busy(); }));
    REQUIRE(f.tree().selected_node() == a);  // the clicked bookmark shows the tab's folder
    f.window->bookmarks().remove(f.dir("a"));  // the selection moves to a row nearby
    QTest::qWait(50);
    CHECK(f.window->tab()->current_dir() == f.dir("a"));
    CHECK(f.model().bookmarks_header()->children.size() == 1);
}

TEST_CASE("the Bookmarks header's menu manages the bookmarks", "[bookmarks][ui]") {
    Fixture f;
    f.window->bookmarks().add(f.dir("a"));
    const auto items = f.window->tree_menu_items(f.model().bookmarks_header());
    REQUIRE(ui::menu::find(items, "Manage bookmarks") != nullptr);
    CHECK(f.window->tree_menu_items(f.model().volumes_header()).empty());  // other headers have no menu
    QMenu* menu = f.window->build_tree_menu(&f.window->left(), f.model().bookmarks_header());
    REQUIRE(menu != nullptr);
    QAction* manage = ui::find_action(menu, "Manage bookmarks");
    REQUIRE(manage != nullptr);
    manage->trigger();
    delete menu;
    CHECK(f.window->bookmarks_window() != nullptr);
}

TEST_CASE("Ctrl+Shift+B opens one Manage window; the main window's close takes it along", "[bookmarks][ui]") {
    Fixture f;
    f.window->tab()->focus_table();
    QTest::keyClick(f.window->tab()->view(), Qt::Key_B, Qt::ControlModifier | Qt::ShiftModifier);
    REQUIRE(f.window->bookmarks_window() != nullptr);
    QPointer<ui::BookmarksWindow> first(f.window->bookmarks_window());
    CHECK(f.window->manage_bookmarks() == first.data());  // raised, not a second one
    CHECK(first->list()->findChild<QLabel*>()->isVisible());  // no bookmarks yet: the placeholder says how
    f.window->close();
    CHECK(wait_for([&] { return first.isNull(); }));
}

TEST_CASE("the Manage window's keys remove, move and rename; Enter opens and closes it", "[bookmarks][ui]") {
    Fixture f;
    f.window->bookmarks().add(f.dir("a"));
    f.window->bookmarks().add(f.dir("b"));
    f.window->bookmarks().add(f.dir("c"));
    QPointer<ui::BookmarksWindow> w(f.window->manage_bookmarks());
    QListWidget* list = w->list();
    REQUIRE(list->count() == 3);
    CHECK(list->currentRow() == 0);
    CHECK_FALSE(w->button("Move up")->isEnabled());

    QTest::keyClick(list, Qt::Key_Down, Qt::AltModifier);
    CHECK(f.window->bookmarks().items()[1].path == f.dir("a"));
    CHECK(list->currentRow() == 1);  // the moved one stays selected

    QTest::keyClick(list, Qt::Key_Delete);
    CHECK(f.window->bookmarks().items().size() == 2);
    CHECK(list->count() == 2);
    CHECK(list->currentRow() == 1);  // the next one

    QTest::keyClick(list, Qt::Key_F2);
    QDialog* d = open_dialog(w);
    REQUIRE(d != nullptr);  // over this window, not the main window
    auto* editor = d->findChild<QLineEdit*>(QStringLiteral("dialog-editor"));
    editor->setText(QStringLiteral("Last one"));
    d->findChild<QPushButton*>(QStringLiteral("dialog-ok"))->click();
    CHECK(f.window->bookmarks().items()[1].name == "Last one");
    CHECK(w->row_text(1).startsWith(QStringLiteral("Last one\n")));

    QTest::keyClick(list, Qt::Key_Return);
    CHECK(wait_for([&] { return w.isNull(); }));
    CHECK(wait_for([&] { return f.window->tab()->current_dir() == f.dir("c"); }));
}

TEST_CASE("the Manage window marks bookmarks whose folder is gone", "[bookmarks][ui]") {
    Fixture f;
    f.window->bookmarks().add(f.dir("a"));
    f.window->bookmarks().add(f.dir("b"));
    fs::remove(f.dir("b"));
    ui::BookmarksWindow* w = f.window->manage_bookmarks();
    CHECK(wait_for([&] { return w->row_text(1).endsWith(QStringLiteral("(not found)")); }));
    CHECK_FALSE(w->row_text(0).endsWith(QStringLiteral("(not found)")));
}

// UIB-2: the tooltip showed a folder named "<b>x" as markup ("<img src=...>" loads a local picture).
TEST_CASE("the Manage window's tooltips show a bookmarked path as it is", "[bookmarks][ui]") {
    Fixture f;
    const fs::path odd = f.tmp.path() / "<img src=x> <b>x";
    fs::create_directories(odd);
    f.window->bookmarks().add(odd);
    ui::BookmarksWindow* w = f.window->manage_bookmarks();
    REQUIRE(w->list()->count() == 1);
    CHECK(testing::tooltip_shows(w->list()->item(0)->toolTip()) == QString::fromStdString(odd.string()));
}

// UIB-6: every reload started another check; on a dead mount they piled up, one stuck thread each.
TEST_CASE("the Manage window runs one check for missing folders at a time", "[bookmarks][ui]") {
    Fixture f;
    f.window->bookmarks().add(f.dir("a"));
    auto started = std::make_shared<std::atomic<int>>(0);
    auto open = std::make_shared<std::atomic<bool>>(false);
    ui::BookmarksWindow::set_check_hook_for_tests([started, open](const std::stop_token& stop) {
        ++*started;
        while (!open->load() && !stop.stop_requested()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
    });
    ui::BookmarksWindow* w = f.window->manage_bookmarks();
    REQUIRE(wait_for([&] { return started->load() == 1; }));  // the first check hangs (a dead mount)
    f.window->bookmarks().add(f.dir("b"));
    f.window->bookmarks().add(f.dir("c"));
    fs::remove(f.dir("c"));
    w->reload();
    QCoreApplication::processEvents();
    CHECK(started->load() == 1);  // the reloads wait for it
    open->store(true);
    // one more check follows (it sees the bookmarks added meanwhile), not one per reload
    CHECK(wait_for([&] { return w->row_text(2).endsWith(QStringLiteral("(not found)")); }));
    CHECK(started->load() <= 3);
    ui::BookmarksWindow::set_check_hook_for_tests(nullptr);
}

TEST_CASE("a press on the eject button neither selects nor folds the drive", "[eject][ui]") {
    Fixture f;
    const fs::path stick = f.dir("a");
    f.window->set_volume_lister([stick] {
        return std::vector<platform::Volume>{
            {stick.root_path(), "System", platform::VolumeKind::System, -1, -1, false},
            {stick, "STICK", platform::VolumeKind::Removable, 1, 2, true}};
    });
    ui::TreeNode* drive = nullptr;
    REQUIRE(wait_for([&] {
        for (const auto& v : f.model().volumes_header()->children) {
            drive = v->path == stick ? v.get() : drive;
        }
        return drive != nullptr;
    }));
    struct Never final : ui::DriveEjector {
        std::atomic<int>* calls;  // counted on a job thread
        explicit Never(std::atomic<int>* c) : calls(c) {}
        void eject(const std::vector<fs::path>&, const std::stop_token&) override { ++*calls; }
    };
    std::atomic<int> calls{0};
    f.window->set_ejector(std::make_shared<Never>(&calls));
    const fs::path before = f.window->tab()->current_dir();
    const QRect r = f.tree().eject_button_rect(drive);
    REQUIRE_FALSE(r.isEmpty());
    QTest::mouseClick(f.tree().viewport(), Qt::LeftButton, Qt::NoModifier, r.center());
    QTest::mouseDClick(f.tree().viewport(), Qt::LeftButton, Qt::NoModifier, r.center());  // Qt sends only the second
    CHECK(f.tree().selected_node() != drive);
    CHECK_FALSE(f.tree().node_expanded(drive));
    CHECK(wait_for([&] { return calls == 1 && !f.window->is_ejecting(stick); }));  // positive control: it ejected
    CHECK(f.window->tab()->current_dir() == before);
    // the row itself still selects: a click on its label once the eject's message (window-modal) is closed, after the
    // double-click interval (QTest would make the press a double click of the one before, which doesn't select)
    if (QDialog* message = open_dialog(f.window.get())) {
        message->close();
    }
    QTest::qWait(QApplication::doubleClickInterval() + 50);
    f.tree().scrollTo(f.model().index_of(drive));
    const QRect row = f.tree().visualRect(f.model().index_of(drive));
    QTest::mouseClick(f.tree().viewport(), Qt::LeftButton, Qt::NoModifier, QPoint(row.left() + 12, row.center().y()));
    const bool selected = wait_for([&] { return f.tree().selected_node() == drive; });
    ui::TreeNode* now = f.tree().selected_node();
    INFO("row " << row.x() << "," << row.y() << " " << row.width() << "x" << row.height() << "; viewport "
                << f.tree().viewport()->width() << "x" << f.tree().viewport()->height() << "; selected "
                << (now != nullptr ? now->label + " " + now->path.string() : std::string("nothing"))
                << "; dialog open " << (open_dialog(f.window.get()) != nullptr) << "; tab "
                << f.window->tab()->current_dir().string());
    CHECK(selected);
}

// Asked for 2026-12-02: a Recent files section always at the top of the tree, from the files opened in
// fileEm and the desktop's own list.
TEST_CASE("files opened go to the Recent files section at the top of the tree", "[recent][ui]") {
    Fixture f;
    const fs::path note = f.dir("b") / "note.txt";
    const fs::path other = f.dir("c") / "other.md";
    std::ofstream(note) << "n";
    std::ofstream(other) << "o";
    ui::TreeNode* header = f.model().recent_header();
    CHECK(header->row() == 0);  // always there, the top of the tree
    CHECK(f.model().quick_header()->row() == 1);
    CHECK(f.tree().node_expanded(header));
    REQUIRE(header->children.size() == 1);  // a hint while empty, not an item
    CHECK(header->children[0]->kind == ui::TreeNode::Kind::Note);
    CHECK_FALSE(f.model().flags(f.model().index_of(header->children[0].get())) & Qt::ItemIsSelectable);
    REQUIRE(wait_for([&] {
        const ui::TreeNode* sel = f.tree().selected_node();
        return !f.window->busy() && sel != nullptr && sel->path == f.window->tab()->current_dir();
    }));

    platform::Shell::clear_launched();
    f.window->tab()->navigate_to(f.dir("b"));
    REQUIRE(wait_for([&] { return f.window->tab()->current_dir() == f.dir("b") && !f.window->busy(); }));
    f.window->tab()->show_item(note);
    REQUIRE(wait_for([&] { return f.window->tab()->selected_paths() == std::vector<fs::path>{note}; }));
    f.window->open_selection();
    f.window->open_file(other, [](const std::string&) {});
    CHECK(platform::Shell::launched() ==
          std::vector<std::string>{"open " + fs_util::to_utf8(note), "open " + fs_util::to_utf8(other)});
    REQUIRE(header->children.size() == 2);  // the hint went
    CHECK(header->children[0]->path == other);  // newest first
    CHECK(header->children[0]->label == "other.md");
    CHECK(f.window->right().tree().tree_model().recent_header()->children.size() == 2);  // both trees

    // a click selects it in the section and previews it; the tab stays where it is (asked for 2026-12-03)
    f.window->tab()->navigate_to(f.dir("c"));
    REQUIRE(wait_for([&] {
        const ui::TreeNode* sel = f.tree().selected_node();
        return f.window->tab()->current_dir() == f.dir("c") && !f.window->busy() && sel != nullptr &&
               sel->path == f.dir("c");  // the tree followed (and scrolled) first
    }));
    QTest::qWait(100);
    f.window->preview().set_enabled(true);
    ui::TreeNode* item = header->children[1].get();
    f.tree().scrollTo(f.model().index_of(item));
    QTest::qWait(20);
    QRect r = f.tree().visualRect(f.model().index_of(item));
    QTest::mouseClick(f.tree().viewport(), Qt::LeftButton, Qt::NoModifier, QPoint(r.left() + 12, r.center().y()));
    const bool previewed = wait_for([&] {
        const auto& shown = f.window->preview().shown();
        return shown.has_value() && shown->path() == note;
    });
    INFO("selected " << (f.tree().selected_node() ? f.tree().selected_node()->label : std::string("none")) << ", shown "
                     << (f.window->preview().shown() ? fs_util::to_utf8(f.window->preview().shown()->path()) : "none")
                     << ", enabled " << f.window->preview().enabled());
    REQUIRE(previewed);
    CHECK(f.tree().selected_node() == item);
    QTest::qWait(100);
    CHECK(f.window->tab()->current_dir() == f.dir("c"));
    CHECK(f.tree().selected_node() == item);
    f.window->preview().set_enabled(false);

    // Enter on it opens it (and it moves up)
    platform::Shell::clear_launched();
    f.tree().setFocus();
    f.tree().setCurrentIndex(f.model().index_of(header->children[1].get()));
    QTest::keyClick(&f.tree(), Qt::Key_Return);
    CHECK(platform::Shell::launched() == std::vector<std::string>{"open " + fs_util::to_utf8(note)});
    REQUIRE(wait_for([&] { return header->children[0]->path == note; }));

    // kept in the session; Remove and Clear from the menus, then the hint again
    CHECK(RecentFiles(*f.window->services().session).items() == std::vector<fs::path>{note, other});
    f.window->run_recent_command("recent-remove", &f.window->left(), note);
    REQUIRE(header->children.size() == 1);
    f.window->run_recent_command("recent-clear", &f.window->left(), {});
    REQUIRE(header->children.size() == 1);
    CHECK(header->children[0]->kind == ui::TreeNode::Kind::Note);
    CHECK(f.model().recent_header()->row() == 0);
    platform::Shell::clear_launched();
}

TEST_CASE("the desktop's recent files show in the section too, newest first, and can be hidden", "[recent][ui]") {
    // the read the window starts by itself is still under way below, as on a busy computer
    testing::qt_app();  // first: it puts in a reader of its own
    const auto opened = std::make_shared<std::atomic<bool>>(false);
    platform::recent_system::set_reader_for_tests([opened] {
        for (int i = 0; i < 1000 && !*opened; ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        return std::vector<RecentEntry>{};
    });
    Fixture f;
    *opened = true;
    const fs::path theirs = f.dir("a") / "theirs.odt";
    const fs::path mine = f.dir("b") / "mine.txt";
    std::ofstream(theirs) << "t";
    std::ofstream(mine) << "m";
    const auto now = std::chrono::duration_cast<std::chrono::seconds>(
                         std::chrono::system_clock::now().time_since_epoch()).count();
    // the desktop's list as another program left it (a newer entry than our open below)
    platform::recent_system::set_reader_for_tests([theirs, now] { return std::vector<RecentEntry>{{theirs, now + 3600}}; });
    ui::TreeNode* header = f.model().recent_header();
    REQUIRE(wait_for([&] {
        f.window->load_system_recent();  // asked again: it does nothing while another read is under way
        return header->children.size() == 1 && header->children[0]->path == theirs;
    }));
    f.window->open_file(mine, [](const std::string&) {});
    REQUIRE(header->children.size() == 2);
    CHECK(header->children[0]->path == theirs);  // newer
    CHECK(header->children[1]->path == mine);
    // Remove hides it here, the desktop's list stays as it is
    f.window->run_recent_command("recent-remove", &f.window->left(), theirs);
    REQUIRE(header->children.size() == 1);
    f.window->load_system_recent();
    QTest::qWait(100);
    CHECK(header->children.size() == 1);
    CHECK(header->children[0]->path == mine);
    platform::recent_system::set_reader_for_tests([] { return std::vector<RecentEntry>{}; });
    platform::Shell::clear_launched();
}
