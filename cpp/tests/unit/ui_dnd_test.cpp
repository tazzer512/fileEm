// Drag and drop and the selection box (M10). The scenarios in spec/features/ui/drag_drop_and_selection_box.feature
// drive the whole path; these pin the rules and the details a scenario can't show: the toolkit-free arithmetic,
// what a drag carries, which presses drag and which draw the box, and that the Move / Copy question never
// opens before the drag ended.
#include <QApplication>
#include <QDrag>
#include <QElapsedTimer>
#include <QMimeData>
#include <QMouseEvent>
#include <QPushButton>
#include <QScrollBar>
#include <catch2/catch_test_macros.hpp>
#include <fstream>

#include "core/dnd.h"
#include "core/places.h"
#include "ui/tree_model.h"
#include "core/marquee.h"
#include "core/session.h"
#include "qt_app.h"
#include "temp_dir.h"
#include "ui/dnd.h"
#include "ui/explorer_side.h"
#include "ui/file_table.h"
#include "ui/folder_tree.h"
#include "ui/main_window.h"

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
    ~Fixture() { ui::drag::set_executor(nullptr); }
    void file(const std::string& name) {
        fs::create_directories((tmp.path() / name).parent_path());
        std::ofstream(tmp.path() / name) << "x";
    }
    void folder(const std::string& name) { fs::create_directories(tmp.path() / name); }
    void start() {
        window = std::make_unique<ui::MainWindow>(Session::load(tmp.path() / "config" / "session.properties"));
        window->show();
        window->activateWindow();
        wait_idle();
        ui::FileTab* tab = window->tab();
        tab->navigate_to(tmp.path());
        REQUIRE(wait_for([&] { return tab->current_dir() == tmp.path() && !tab->navigating(); }));
        wait_idle();
    }
    void wait_idle() {
        wait_for([&] { return !window->busy(); });
        for (int i = 0; i < 3; ++i) {
            QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        }
    }
    ui::FileTable& table() { return *window->tab()->table(); }
    int row(const std::string& name) {
        for (int r = 0; r < table().list_model().rowCount(); ++r) {
            if (table().list_model().entry(r).name() == name) {
                return r;
            }
        }
        FAIL("no row " << name);
        return -1;
    }
    std::vector<std::string> selected() {
        std::vector<std::string> out;
        for (const FileEntry& e : table().selected_entries()) {
            out.push_back(e.name());
        }
        return out;
    }
    void mouse(QWidget* w, QEvent::Type type, const QPoint& pos, Qt::MouseButtons buttons,
               Qt::KeyboardModifiers mods = {}) {
        QMouseEvent e(type, pos, w->mapToGlobal(pos),
                      type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton, buttons, mods);
        QCoreApplication::sendEvent(w, &e);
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
    /// What the platform does when a drag comes over `target`: an enter, then a move. Whether it is accepted.
    static bool drag_over(QWidget* target, const QPoint& pos, const QMimeData* mime, Qt::DropAction* action = nullptr) {
        const Qt::DropActions actions = Qt::CopyAction | Qt::MoveAction;
        QDragEnterEvent enter(pos, actions, mime, Qt::LeftButton, {});
        enter.ignore();
        QCoreApplication::sendEvent(target, &enter);
        QDragMoveEvent move(pos, actions, mime, Qt::LeftButton, {});
        move.ignore();
        QCoreApplication::sendEvent(target, &move);
        if (action != nullptr) {
            *action = move.dropAction();
        }
        return move.isAccepted();
    }
    /// A drop of `mime` on `target` at `pos`, after the enter and move every drag comes with.
    static bool drop_on(QWidget* target, const QPoint& pos, const QMimeData* mime, Qt::DropAction* action = nullptr) {
        Qt::DropAction proposed = Qt::IgnoreAction;
        if (!drag_over(target, pos, mime, &proposed)) {
            return false;
        }
        QDropEvent drop(pos, Qt::CopyAction | Qt::MoveAction, mime, Qt::NoButton, {});
        drop.setDropAction(proposed);
        drop.ignore();
        QCoreApplication::sendEvent(target, &drop);
        if (action != nullptr) {
            *action = drop.dropAction();
        }
        return drop.isAccepted();
    }
    /// A drag starting at the name of `name` and dropping on `target` at `pos`, delivered inside the drag.
    void drag_from_name(const std::string& name, QWidget* target, const QPoint& pos,
                        std::function<void()> inside = nullptr) {
        ui::drag::set_executor([=](QDrag* drag) {
            Qt::DropAction action = Qt::IgnoreAction;
            if (!drag_over(target, pos, drag->mimeData(), &action)) {
                return;
            }
            QDropEvent drop(pos, Qt::CopyAction | Qt::MoveAction, drag->mimeData(), Qt::NoButton, {});
            drop.setDropAction(action);
            QCoreApplication::sendEvent(target, &drop);
            if (inside) {
                inside();
            }
        });
        const QPoint from = table().name_point(row(name));
        mouse(table().viewport(), QEvent::MouseButtonPress, from, Qt::LeftButton);
        mouse(table().viewport(), QEvent::MouseMove, from + QPoint(24, 0), Qt::LeftButton);
        ui::drag::set_executor(nullptr);
        mouse(table().viewport(), QEvent::MouseButtonRelease, from + QPoint(24, 0), Qt::NoButton);
    }
};

}  // namespace

TEST_CASE("a drop is refused onto the dragged items and where they all are already", "[dnd]") {
    const fs::path a = "/x/a", b = "/x/b", folder = "/x/folder";
    CHECK(dnd::can_drop({a}, folder));
    CHECK(dnd::can_drop({a, "/y/c"}, folder));
    CHECK_FALSE(dnd::can_drop({folder}, folder));                // onto itself
    CHECK_FALSE(dnd::can_drop({folder}, folder / "sub"));        // into itself
    CHECK_FALSE(dnd::can_drop({a, b}, "/x"));                    // they are in it
    CHECK(dnd::can_drop({a, "/y/c"}, "/x"));                     // one of them isn't: it moves
    CHECK_FALSE(dnd::can_drop({a, folder}, folder / "sub"));     // one of them contains the target
    CHECK_FALSE(dnd::can_drop({}, folder));
    CHECK_FALSE(dnd::can_drop({a}, ""));
}

TEST_CASE("the selection box takes the rows between the anchor and the mouse in content coordinates", "[dnd]") {
    using marquee::Rows;
    CHECK(marquee::rows_between(10, 70, 24, 10) == Rows{0, 2});
    CHECK(marquee::rows_between(70, 10, 24, 10) == Rows{0, 2});       // upwards
    CHECK(marquee::rows_between(100, 5000, 24, 10) == Rows{4, 9});    // clamped to the last row
    CHECK(marquee::rows_between(-30, -5, 24, 10).empty());            // above the first row
    CHECK(marquee::rows_between(-30, 30, 24, 10) == Rows{0, 1});
    CHECK(marquee::rows_between(0, 10, 24, 0).empty());
    CHECK(marquee::focus_row(-5, 24, 10) == 0);
    CHECK(marquee::focus_row(5000, 24, 10) == 9);
    CHECK(marquee::focus_row(30, 24, 0) == -1);

    const std::vector<bool> base{false, true, false, false};
    CHECK(marquee::selection(base, {1, 2}, false) == std::vector<bool>{false, true, true, false});  // Shift adds
    CHECK(marquee::selection(base, {1, 2}, true) == std::vector<bool>{false, false, true, false});  // Ctrl toggles
    CHECK(marquee::selection(base, {0, -1}, true) == base);

    CHECK(marquee::scroll_step(50, 0, 100) == 0);
    CHECK(marquee::scroll_step(-20, 0, 100) == -10);
    CHECK(marquee::scroll_step(-1000, 0, 100) == -40);
    CHECK(marquee::scroll_step(160, 0, 100) == 30);
}

TEST_CASE("a drag carries file URLs, also for names that are not UTF-8", "[qt][dnd]") {
    fileem::testing::qt_app();
    std::vector<fs::path> paths{"/tmp/plain.txt", "/tmp/sp ace/\xE2\x82\xAC.txt"};
#ifndef _WIN32
    paths.emplace_back("/tmp/raw-\xFF\xFE.bin");
#endif
    std::unique_ptr<QMimeData> mime(ui::drag::make_mime(paths));
    CHECK(mime->hasFormat(QStringLiteral("text/uri-list")));
    CHECK(ui::drag::files(mime.get()) == paths);
    QMimeData none;
    CHECK(ui::drag::files(&none).empty());
    CHECK(ui::drag::files(nullptr).empty());
    {
        std::vector<ui::drag::Item> items;
        for (const fs::path& p : paths) {
            items.push_back({p, false});
        }
        CHECK_FALSE(ui::drag::image(items).isNull());  // none of these exists: the image never asks the file system
    }
}

TEST_CASE("a drag of our own is accepted as Move, one from another application as Copy", "[qt][dnd]") {
    fileem::testing::qt_app();
    Fixture f;
    f.file("a.txt");
    f.folder("into");
    f.start();
    std::unique_ptr<QMimeData> mime(ui::drag::make_mime({f.tmp.path() / "a.txt"}));
    const QPoint pos = f.table().name_point(f.row("into"));

    // another application: it offers Move and Copy, we take Copy (it must not delete the original itself)
    Qt::DropAction theirs = Qt::IgnoreAction;
    CHECK(Fixture::drag_over(f.table().viewport(), pos, mime.get(), &theirs));
    CHECK(theirs == Qt::CopyAction);

    // our own: Move (the question offers Copy afterwards)
    Qt::DropAction ours = Qt::IgnoreAction;
    ui::drag::set_executor([&](QDrag*) {
        Fixture::drag_over(f.table().viewport(), pos, mime.get(), &ours);
    });
    const QPoint from = f.table().name_point(f.row("a.txt"));
    f.mouse(f.table().viewport(), QEvent::MouseButtonPress, from, Qt::LeftButton);
    f.mouse(f.table().viewport(), QEvent::MouseMove, from + QPoint(24, 0), Qt::LeftButton);
    f.mouse(f.table().viewport(), QEvent::MouseButtonRelease, from + QPoint(24, 0), Qt::NoButton);
    CHECK(ours == Qt::MoveAction);
    ui::drag::set_executor(nullptr);
}

TEST_CASE("the Move or Copy question waits until the drag that dropped has ended", "[qt][dnd]") {
    fileem::testing::qt_app();
    Fixture f;
    f.file("a.txt");
    f.folder("into");
    f.start();
    bool asked_inside = true;
    f.drag_from_name("a.txt", f.table().viewport(), f.table().name_point(f.row("into")), [&] {
        // still inside the drag: its event loop holds the mouse grab, a dialog opened now takes no clicks
        for (int i = 0; i < 5; ++i) {
            QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        }
        asked_inside = Fixture::dialog() != nullptr;
    });
    CHECK_FALSE(asked_inside);
    REQUIRE(wait_for([] { return Fixture::dialog() != nullptr; }));
    CHECK(Fixture::dialog()->windowTitle() == QStringLiteral("Move or copy"));
    Fixture::click("Move");
    REQUIRE(wait_for([&] { return fs::exists(f.tmp.path() / "into" / "a.txt") && !fs::exists(f.tmp.path() / "a.txt"); }));
}

TEST_CASE("a drop from another application asks right after the drop event, never inside it", "[qt][dnd]") {
    fileem::testing::qt_app();
    Fixture f;
    f.file("elsewhere/e.txt");
    f.folder("into");
    f.start();
    std::unique_ptr<QMimeData> mime(ui::drag::make_mime({f.tmp.path() / "elsewhere" / "e.txt"}));
    const QPoint pos = f.table().name_point(f.row("into"));
    Qt::DropAction action = Qt::IgnoreAction;
    CHECK(Fixture::drop_on(f.table().viewport(), pos, mime.get(), &action));
    CHECK(action == Qt::CopyAction);
    CHECK(Fixture::dialog() == nullptr);  // not inside the event
    REQUIRE(wait_for([] { return Fixture::dialog() != nullptr; }));
    Fixture::click("Copy");
    REQUIRE(wait_for([&] { return fs::exists(f.tmp.path() / "into" / "e.txt"); }));
    CHECK(fs::exists(f.tmp.path() / "elsewhere" / "e.txt"));
}

TEST_CASE("a press on a name drags, a press anywhere else draws the box", "[qt][dnd]") {
    fileem::testing::qt_app();
    Fixture f;
    for (const char* n : {"a.txt", "b.txt", "c.txt", "d.txt"}) {
        f.file(n);
    }
    f.start();
    int drags = 0;
    ui::drag::set_executor([&](QDrag*) { ++drags; });
    QWidget* vp = f.table().viewport();

    const QPoint size_cell = f.table().cell_point(f.row("a.txt"), columns::Column::Size);
    f.mouse(vp, QEvent::MouseButtonPress, size_cell, Qt::LeftButton);
    f.mouse(vp, QEvent::MouseMove, size_cell + QPoint(0, 60), Qt::LeftButton);
    CHECK(f.table().marquee_active());
    CHECK(drags == 0);
    f.mouse(vp, QEvent::MouseButtonRelease, size_cell + QPoint(0, 60), Qt::NoButton);
    CHECK_FALSE(f.table().marquee_active());

    const QPoint name = f.table().name_point(f.row("a.txt"));
    f.mouse(vp, QEvent::MouseButtonPress, name, Qt::LeftButton);
    f.mouse(vp, QEvent::MouseMove, name + QPoint(0, 60), Qt::LeftButton);  // drag distance is Manhattan: 60 is past it
    CHECK_FALSE(f.table().marquee_active());
    CHECK(drags == 1);
    f.mouse(vp, QEvent::MouseButtonRelease, name + QPoint(0, 60), Qt::NoButton);

    // to the right of the name's text is not the name any more (on a row that is not selected)
    f.table().restore_selection({f.tmp.path() / "a.txt"}, false);
    const int b = f.row("b.txt");
    REQUIRE_FALSE(f.table().selectionModel()->isRowSelected(b, QModelIndex()));
    const QPoint right_of_text = QPoint(f.table().visualRect(f.table().list_model().index(b, 0)).right() - 5,
                                        f.table().name_point(b).y());
    f.mouse(vp, QEvent::MouseButtonPress, right_of_text, Qt::LeftButton);
    f.mouse(vp, QEvent::MouseMove, right_of_text + QPoint(0, 60), Qt::LeftButton);
    CHECK(f.table().marquee_active());
    f.mouse(vp, QEvent::MouseButtonRelease, right_of_text + QPoint(0, 60), Qt::NoButton);
    ui::drag::set_executor(nullptr);
}

TEST_CASE("a press anywhere on a selected row drags the whole selection; with Ctrl it draws the box",
          "[qt][dnd]") {
    fileem::testing::qt_app();
    Fixture f;
    for (const char* n : {"a.txt", "b.txt", "c.txt", "d.txt"}) {
        f.file(n);
    }
    f.start();
    QWidget* vp = f.table().viewport();
    f.table().restore_selection({f.tmp.path() / "a.txt", f.tmp.path() / "b.txt"}, false);

    std::vector<fs::path> dragged;
    int drags = 0;
    ui::drag::set_executor([&](QDrag* d) {
        ++drags;
        dragged = ui::drag::files(d->mimeData());
    });
    for (const auto column : {columns::Column::Size, columns::Column::Modified}) {
        const QPoint cell = f.table().cell_point(f.row("b.txt"), column);
        f.mouse(vp, QEvent::MouseButtonPress, cell, Qt::LeftButton);
        f.mouse(vp, QEvent::MouseMove, cell + QPoint(0, 60), Qt::LeftButton);
        CHECK_FALSE(f.table().marquee_active());
        f.mouse(vp, QEvent::MouseButtonRelease, cell + QPoint(0, 60), Qt::NoButton);
    }
    const QPoint right_of_text =
        QPoint(f.table().visualRect(f.table().list_model().index(f.row("a.txt"), 0)).right() - 5,
               f.table().name_point(f.row("a.txt")).y());
    f.mouse(vp, QEvent::MouseButtonPress, right_of_text, Qt::LeftButton);
    f.mouse(vp, QEvent::MouseMove, right_of_text + QPoint(30, 0), Qt::LeftButton);
    f.mouse(vp, QEvent::MouseButtonRelease, right_of_text + QPoint(30, 0), Qt::NoButton);
    CHECK(drags == 3);
    CHECK(dragged == std::vector<fs::path>{f.tmp.path() / "a.txt", f.tmp.path() / "b.txt"});

    // Ctrl on a selected row's Size cell: the box, which toggles
    const QPoint size_b = f.table().cell_point(f.row("b.txt"), columns::Column::Size);
    const QPoint size_c = f.table().cell_point(f.row("c.txt"), columns::Column::Size);
    f.mouse(vp, QEvent::MouseButtonPress, size_b, Qt::LeftButton, Qt::ControlModifier);
    f.mouse(vp, QEvent::MouseMove, size_c, Qt::LeftButton, Qt::ControlModifier);
    CHECK(f.table().marquee_active());
    f.mouse(vp, QEvent::MouseButtonRelease, size_c, Qt::NoButton, Qt::ControlModifier);
    CHECK(drags == 3);
    CHECK(f.selected() == std::vector<std::string>{"a.txt", "c.txt"});
    ui::drag::set_executor(nullptr);
}

TEST_CASE("dragging a selected name keeps the whole selection; the box with Ctrl toggles, with Shift adds",
          "[qt][dnd]") {
    fileem::testing::qt_app();
    Fixture f;
    for (const char* n : {"a.txt", "b.txt", "c.txt", "d.txt"}) {
        f.file(n);
    }
    f.start();
    QWidget* vp = f.table().viewport();
    f.table().restore_selection({f.tmp.path() / "a.txt", f.tmp.path() / "b.txt"}, false);

    std::vector<fs::path> dragged;
    ui::drag::set_executor([&](QDrag* d) { dragged = ui::drag::files(d->mimeData()); });
    const QPoint b = f.table().name_point(f.row("b.txt"));
    f.mouse(vp, QEvent::MouseButtonPress, b, Qt::LeftButton);
    f.mouse(vp, QEvent::MouseMove, b + QPoint(30, 0), Qt::LeftButton);
    f.mouse(vp, QEvent::MouseButtonRelease, b + QPoint(30, 0), Qt::NoButton);
    ui::drag::set_executor(nullptr);
    CHECK(dragged == std::vector<fs::path>{f.tmp.path() / "a.txt", f.tmp.path() / "b.txt"});

    // Ctrl: the box flips the rows it touches (b is selected, c and d are not)
    const auto box = [&](Qt::KeyboardModifiers mods, const std::string& to) {
        const QRect last = f.table().visualRect(f.table().list_model().index(f.table().list_model().rowCount() - 1, 0));
        const QPoint start(vp->width() / 2, last.bottom() + 20);
        const QPoint end = f.table().cell_point(f.row(to), columns::Column::Modified);
        f.mouse(vp, QEvent::MouseButtonPress, start, Qt::LeftButton, mods);
        f.mouse(vp, QEvent::MouseMove, end, Qt::LeftButton, mods);
        f.mouse(vp, QEvent::MouseButtonRelease, end, Qt::NoButton, mods);
    };
    f.table().restore_selection({f.tmp.path() / "b.txt"}, false);
    box(Qt::ControlModifier, "b.txt");  // from below d up to b: toggles b, c, d
    CHECK(f.selected() == std::vector<std::string>{"c.txt", "d.txt"});
    box(Qt::ShiftModifier, "c.txt");    // adds c, d to what is selected
    CHECK(f.selected() == std::vector<std::string>{"c.txt", "d.txt"});
    box(Qt::NoModifier, "d.txt");
    CHECK(f.selected() == std::vector<std::string>{"d.txt"});
}

TEST_CASE("the folder row a drag is over is marked, files and empty space drop into the tab's folder", "[qt][dnd]") {
    fileem::testing::qt_app();
    Fixture f;
    f.file("a.txt");
    f.file("elsewhere/e.txt");
    f.folder("into");
    f.start();
    std::unique_ptr<QMimeData> mime(ui::drag::make_mime({f.tmp.path() / "elsewhere" / "e.txt"}));
    QWidget* vp = f.table().viewport();
    const auto over = [&](const QPoint& pos) { return Fixture::drag_over(vp, pos, mime.get()); };
    CHECK(over(f.table().name_point(f.row("into"))));
    CHECK(f.table().drop_row() == f.row("into"));
    CHECK(over(f.table().name_point(f.row("a.txt"))));  // a file: the tab's folder takes it
    CHECK(f.table().drop_row() == -1);
    CHECK(over(QPoint(vp->width() / 2, vp->height() - 3)));
    CHECK(f.table().drop_row() == -1);

    const auto over_with = [&](const QMimeData* m) { return Fixture::drag_over(vp, QPoint(vp->width() / 2, vp->height() - 3), m); };
    std::unique_ptr<QMimeData> inside(ui::drag::make_mime({f.tmp.path() / "a.txt"}));
    CHECK_FALSE(over_with(inside.get()));  // it is in the folder already
}

TEST_CASE("the list scrolls while the box is dragged past its edge, the anchor stays on its row", "[qt][dnd]") {
    fileem::testing::qt_app();
    Fixture f;
    for (int i = 0; i < 200; ++i) {
        char name[32];
        std::snprintf(name, sizeof name, "f%03d.txt", i);
        f.file(name);
    }
    f.start();
    QWidget* vp = f.table().viewport();
    f.table().scrollToBottom();
    const int last = f.table().list_model().rowCount() - 1;
    const QPoint start = f.table().cell_point(last, columns::Column::Size);
    f.mouse(vp, QEvent::MouseButtonPress, start, Qt::LeftButton);
    f.mouse(vp, QEvent::MouseMove, start - QPoint(0, 100), Qt::LeftButton);
    const int before = f.table().verticalScrollBar()->value();
    f.mouse(vp, QEvent::MouseMove, QPoint(start.x(), -20), Qt::LeftButton);
    REQUIRE(wait_for([&] { return f.table().verticalScrollBar()->value() < before - 300; }));
    CHECK(f.table().selectionModel()->isRowSelected(last, QModelIndex()));
    CHECK(f.table().selected_paths().size() > 15);
    const int scrolled = f.table().verticalScrollBar()->value();
    f.mouse(vp, QEvent::MouseButtonRelease, QPoint(start.x(), -20), Qt::NoButton);
    f.table().scrollToTop();
    QCoreApplication::processEvents();
    CHECK_FALSE(f.table().marquee_active());
    CHECK(f.table().verticalScrollBar()->value() <= scrolled);  // the timer stopped with the box
}

TEST_CASE("a folder in the tree drags with its path, a drop on a tree folder asks Move or Copy", "[qt][dnd]") {
    fileem::testing::qt_app();
    Fixture f;
    f.folder("src");
    f.folder("dst");
    f.file("src/s.txt");
    f.start();
    ui::FolderTree& tree = f.window->left().tree();
    REQUIRE(wait_for([&] { return tree.tree_model().find(f.tmp.path() / "src") != nullptr; }));
    ui::TreeNode* src = tree.tree_model().find(f.tmp.path() / "src");
    ui::TreeNode* dst = tree.tree_model().find(f.tmp.path() / "dst");
    REQUIRE(dst != nullptr);
    tree.scrollTo(tree.tree_model().index_of(src));
    const QPoint from = tree.visualRect(tree.tree_model().index_of(src)).center();
    std::vector<fs::path> dragged;
    ui::drag::set_executor([&](QDrag* d) { dragged = ui::drag::files(d->mimeData()); });
    f.mouse(tree.viewport(), QEvent::MouseButtonPress, from, Qt::LeftButton);
    f.mouse(tree.viewport(), QEvent::MouseMove, from + QPoint(40, 0), Qt::LeftButton);
    f.mouse(tree.viewport(), QEvent::MouseButtonRelease, from + QPoint(40, 0), Qt::NoButton);
    ui::drag::set_executor(nullptr);
    CHECK(dragged == std::vector<fs::path>{f.tmp.path() / "src"});

    std::unique_ptr<QMimeData> mime(ui::drag::make_mime({f.tmp.path() / "src"}));
    const QPoint onto = tree.visualRect(tree.tree_model().index_of(dst)).center();
    CHECK(Fixture::drop_on(tree.viewport(), onto, mime.get()));
    CHECK(Fixture::dialog() == nullptr);
    REQUIRE(wait_for([] { return Fixture::dialog() != nullptr; }));
    Fixture::click("Move");
    REQUIRE(wait_for([&] { return fs::exists(f.tmp.path() / "dst" / "src" / "s.txt"); }));
    CHECK_FALSE(fs::exists(f.tmp.path() / "src"));
}

TEST_CASE("a dropped path with a trailing slash or another spelling of the folder is still refused", "[dnd]") {
    CHECK_FALSE(dnd::can_drop({"/x/dir/"}, "/x"));       // file:///x/dir/ names the folder /x/dir, which is in /x
    CHECK_FALSE(dnd::can_drop({"/x/./dir"}, "/x/"));
    CHECK(dnd::can_drop({"/x/dir/"}, "/y"));
    CHECK(dnd::clean("/x/dir/") == fs::path("/x/dir"));
    QMimeData m;
    m.setUrls({QUrl(QStringLiteral("file:///x/dir/"))});
    fileem::testing::qt_app();
    CHECK(ui::drag::files(&m) == std::vector<fs::path>{"/x/dir"});
}

TEST_CASE("a file URL on another host is not taken for the local path", "[qt][dnd]") {
    fileem::testing::qt_app();
    QMimeData m;
    m.setUrls({QUrl(QStringLiteral("file:///x/local")), QUrl(QStringLiteral("file://localhost/x/named-localhost")),
               QUrl(QStringLiteral("file://LocalHost/x/any-case")), QUrl(QStringLiteral("file://otherhost/x/remote"))});
#ifdef _WIN32
    // Windows: another host is a share (UNC), which is a path of its own
    const std::vector<fs::path> got = ui::drag::files(&m);
    REQUIRE(got.size() == 4);
    CHECK(got[3].wstring().find(L"otherhost") != std::wstring::npos);
#else
    CHECK(ui::drag::files(&m) ==
          std::vector<fs::path>{"/x/local", "/x/named-localhost", "/x/any-case"});  // positive control: local ones pass
#endif
}

TEST_CASE("a source that only moves gets no drop: it would delete its originals before our copy ran", "[qt][dnd]") {
    fileem::testing::qt_app();
    Fixture f;
    f.file("elsewhere/e.txt");
    f.folder("into");
    f.start();
    std::unique_ptr<QMimeData> mime(ui::drag::make_mime({f.tmp.path() / "elsewhere" / "e.txt"}));
    const QPoint pos = f.table().name_point(f.row("into"));
    const auto offer = [&](Qt::DropActions actions) {
        QDragEnterEvent enter(pos, actions, mime.get(), Qt::LeftButton, {});
        enter.ignore();
        QCoreApplication::sendEvent(f.table().viewport(), &enter);
        QDragMoveEvent move(pos, actions, mime.get(), Qt::LeftButton, {});
        move.ignore();
        QCoreApplication::sendEvent(f.table().viewport(), &move);
        return move.isAccepted();
    };
    CHECK(offer(Qt::CopyAction));  // positive control: the same drop is taken when Copy is offered
    CHECK_FALSE(offer(Qt::MoveAction));
    QDropEvent drop(pos, Qt::MoveAction, mime.get(), Qt::NoButton, {});
    drop.ignore();
    QCoreApplication::sendEvent(f.table().viewport(), &drop);
    CHECK_FALSE(drop.isAccepted());
    QCoreApplication::processEvents();
    CHECK(Fixture::dialog() == nullptr);
}

TEST_CASE("starting a drag never asks the file system, so an entry that can't be stat'ed drags", "[qt][dnd]") {
    fileem::testing::qt_app();
    Fixture f;
    f.file("a.txt");
    fs::create_symlink(f.tmp.path() / "loop", f.tmp.path() / "loop");  // stat() fails with ELOOP
    f.start();
    int drags = 0;
    std::vector<fs::path> got;
    ui::drag::set_executor([&](QDrag* d) {
        ++drags;
        got = ui::drag::files(d->mimeData());
    });
    const QPoint from = f.table().name_point(f.row("loop"));
    f.mouse(f.table().viewport(), QEvent::MouseButtonPress, from, Qt::LeftButton);
    f.mouse(f.table().viewport(), QEvent::MouseMove, from + QPoint(30, 0), Qt::LeftButton);  // would throw before
    f.mouse(f.table().viewport(), QEvent::MouseButtonRelease, from + QPoint(30, 0), Qt::NoButton);
    ui::drag::set_executor(nullptr);
    CHECK(drags == 1);
    CHECK(got == std::vector<fs::path>{f.tmp.path() / "loop"});
}

TEST_CASE("the tree may free the pressed item before the drag starts", "[qt][dnd]") {
    fileem::testing::qt_app();
    Fixture f;
    f.start();
    ui::FolderTree& tree = f.window->left().tree();
    ui::TreeModel& m = tree.tree_model();
    const auto quick = [&]() -> QModelIndex {
        for (int r = 0; r < m.rowCount(); ++r) {
            const QModelIndex h = m.index(r, 0);
            for (int c = 0; c < m.rowCount(h); ++c) {
                if (m.index(c, 0, h).data(ui::KindRole).toInt() == int(ui::TreeNode::Kind::Quick)) {
                    return m.index(c, 0, h);
                }
            }
        }
        return {};
    };
    REQUIRE(wait_for([&] { return quick().isValid(); }));
    const QModelIndex q = quick();
    tree.scrollTo(q);
    const QPoint from = tree.visualRect(q).center();
    const fs::path pressed = fs::path(q.data(ui::NodePathRole).toString().toStdString());
    std::vector<fs::path> dragged;
    ui::drag::set_executor([&](QDrag* d) { dragged = ui::drag::files(d->mimeData()); });
    f.mouse(tree.viewport(), QEvent::MouseButtonPress, from, Qt::LeftButton);
    m.set_quick_access({places::Place{f.tmp.path(), "Other", ""}});  // frees the pressed node (a reload does too)
    f.mouse(tree.viewport(), QEvent::MouseMove, from + QPoint(40, 0), Qt::LeftButton);
    f.mouse(tree.viewport(), QEvent::MouseButtonRelease, from + QPoint(40, 0), Qt::NoButton);
    ui::drag::set_executor(nullptr);
    CHECK(dragged == std::vector<fs::path>{pressed});  // under ASan: no use after free
}
