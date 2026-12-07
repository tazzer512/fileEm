// The view modes (M11): the grid sharing the table's items and selection, Space marking, item sizes in the
// session, and the thumbnails' behaviour in a window (stale results, load sizes, damaged files). The scenarios
// in spec/features/ui/view_modes_and_thumbnails.feature drive the same code; these pin the details and the
// regressions.
#include <QApplication>
#include <QCoreApplication>
#include <QDragMoveEvent>
#include <QElapsedTimer>
#include <QHeaderView>
#include <QScrollBar>
#include <QKeyEvent>
#include <atomic>
#include <optional>
#include <thread>
#include <QImage>
#include <QMenu>
#include <QTest>
#include <catch2/catch_test_macros.hpp>
#include <fstream>

#include "../fixtures/fixtures_qt.h"
#include "core/dispatcher.h"
#include "core/session.h"
#include "img/decode.h"
#include "qt_app.h"
#include "temp_dir.h"
#include "ui/dnd.h"
#include "ui/explorer_side.h"
#include "ui/file_grid.h"
#include "ui/file_table.h"
#include "ui/main_window.h"
#include "ui/thumbnails.h"

using namespace fileem;
using fileem::testing::TempDir;
using view::Mode;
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

void write(const fs::path& p, const std::string& content = "x") {
    fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary) << content;
}

void write_bytes(const fs::path& p, const fixtures::Bytes& bytes) {
    fs::create_directories(p.parent_path());
    std::ofstream out(p, std::ios::binary);
    out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
}

/// A window on a temp session and a temp home (never the user's own).
struct Fixture {
    TempDir tmp;
    fs::path session_file = tmp.path() / "config" / "session.properties";
    fs::path dir = tmp.path() / "files";
    std::unique_ptr<ui::MainWindow> window;

    Fixture() {
        testing::qt_app();
        fs::create_directories(tmp.path() / "home");
        fs::create_directories(tmp.path() / "config");
        fs::create_directories(dir);
        qputenv("HOME", QByteArray::fromStdString((tmp.path() / "home").string()));
        qputenv("USERPROFILE", QByteArray::fromStdString((tmp.path() / "home").string()));
        qputenv("FILEEM_CONFIG_DIR", QByteArray::fromStdString((tmp.path() / "config").string()));
        qputenv("FILEEM_NO_LAUNCH", "1");
    }
    void start() {
        window = std::make_unique<ui::MainWindow>(Session::load(session_file));
        window->resize(1000, 700);
        window->show();
        window->activateWindow();
        show(dir);
    }
    ui::FileTab* tab() { return window->tab(); }
    void show(const fs::path& d) {
        tab()->navigate_to(d);
        REQUIRE(wait_for([&] { return tab()->current_dir() == d && !tab()->navigating(); }));
        wait_idle();
    }
    void wait_idle() {
        wait_for([&] { return !window->busy(); });
        for (int i = 0; i < 3; ++i) {
            QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        }
    }
    void key(Qt::Key key, Qt::KeyboardModifiers mods = {}) {
        QTest::keyClick(window->windowHandle(), key, mods);
        QCoreApplication::processEvents();
    }
    void type(const char* text) {
        for (const char* c = text; *c != 0; ++c) {
            QTest::keyClick(window->windowHandle(), *c);
        }
        QCoreApplication::processEvents();
    }
    std::vector<std::string> selected() {
        std::vector<std::string> out;
        for (const FileEntry& e : tab()->selected_entries()) {
            out.push_back(e.name());
        }
        return out;
    }
    std::string focused() {
        const int row = tab()->table()->focused_row();
        return row < 0 ? "" : tab()->list_model().entry(row).name();
    }
    void view(Mode m) {
        tab()->set_view_mode(m);
        tab()->focus_table();
        wait_idle();
    }
    ui::FileGrid& grid() { return *tab()->grid(); }
    void click(int row, Qt::KeyboardModifiers mods = {}) {
        QTest::mouseClick(&grid(), Qt::LeftButton, mods, grid().center_of(row));
        QCoreApplication::processEvents();
    }
};

using Names = std::vector<std::string>;

}  // namespace

TEST_CASE("every view shows the table's items and shares its selection and focus", "[ui][qt][views]") {
    Fixture f;
    for (const char* n : {"a.txt", "b.txt", "c.txt"}) {
        write(f.dir / n);
    }
    fs::create_directories(f.dir / "sub");
    f.start();
    f.tab()->table()->select_only(2);  // b.txt (the folder comes first)
    for (Mode m : view::kAll) {
        f.view(m);
        CHECK(f.selected() == Names{"b.txt"});
        CHECK(f.focused() == "b.txt");
        CHECK(f.tab()->shown_names() == Names{"sub", "a.txt", "b.txt", "c.txt"});
        if (m != Mode::Details) {
            CHECK(f.grid().visible_indices() == std::vector<int>{0, 1, 2, 3});
            CHECK(f.grid().isVisible());
            CHECK_FALSE(f.tab()->table()->isVisible());
        } else if (f.tab()->grid() != nullptr) {
            CHECK_FALSE(f.grid().isVisible());
        }
    }
    // a selection made in the grid is the table's
    f.view(Mode::LargeIcons);
    f.click(1);
    f.click(3, Qt::ControlModifier);
    CHECK(f.selected() == Names{"a.txt", "c.txt"});
    f.view(Mode::Details);
    CHECK(f.selected() == Names{"a.txt", "c.txt"});
}

TEST_CASE("Space marks items and the arrows move only the focus until the selection is made another way",
          "[ui][qt][views]") {
    Fixture f;
    for (const char* n : {"a.txt", "b.txt", "c.txt", "d.txt", "e.txt"}) {
        write(f.dir / n);
    }
    f.start();
    f.tab()->focus_table();
    f.tab()->table()->focus_row(0);
    f.key(Qt::Key_Space);
    CHECK(f.selected() == Names{"a.txt"});
    f.key(Qt::Key_Down);
    f.key(Qt::Key_Down);
    CHECK(f.selected() == Names{"a.txt"});  // the marks stay
    CHECK(f.focused() == "c.txt");
    f.key(Qt::Key_Space);
    CHECK(f.selected() == Names{"a.txt", "c.txt"});
    f.key(Qt::Key_End);
    CHECK(f.selected() == Names{"a.txt", "c.txt"});
    CHECK(f.focused() == "e.txt");
    f.key(Qt::Key_Home);
    CHECK(f.focused() == "a.txt");

    SECTION("Shift+arrows select a range again and end the marking") {
        f.key(Qt::Key_Down, Qt::ShiftModifier);
        CHECK_FALSE(f.tab()->table()->is_marking());
        f.key(Qt::Key_Down);
        CHECK(f.selected().size() == 1);  // plain arrows select again
    }
    SECTION("a click ends it") {
        QTest::mouseClick(f.tab()->table()->viewport(), Qt::LeftButton, {}, f.tab()->table()->name_point(1));
        f.key(Qt::Key_Down);
        CHECK(f.selected() == Names{"c.txt"});
    }
    SECTION("Ctrl+A ends it") {
        f.tab()->select_all();
        CHECK_FALSE(f.tab()->table()->is_marking());
    }
    SECTION("another folder ends it, a refresh keeps it") {
        f.tab()->refresh();
        f.wait_idle();
        CHECK(f.tab()->table()->is_marking());
        write(f.dir / "sub" / "x.txt");
        f.show(f.dir / "sub");
        CHECK_FALSE(f.tab()->table()->is_marking());
    }
    SECTION("marking goes on after a mark was taken away") {
        f.key(Qt::Key_Space);  // a.txt off
        CHECK(f.selected() == Names{"c.txt"});
        f.key(Qt::Key_Down);  // the focus moves, c.txt stays marked
        CHECK(f.selected() == Names{"c.txt"});
        f.key(Qt::Key_Space);  // b.txt on
        CHECK(f.selected() == Names{"b.txt", "c.txt"});
    }
    SECTION("when the last mark goes the arrows select again") {
        f.key(Qt::Key_Space);  // a.txt off
        f.key(Qt::Key_End);
        f.key(Qt::Key_Space);  // e.txt on
        f.key(Qt::Key_Space);  // e.txt off
        f.key(Qt::Key_Space);  // e.txt on
        f.tab()->table()->selectionModel()->clearSelection();
        CHECK_FALSE(f.tab()->table()->is_marking());
        f.key(Qt::Key_Up);
        CHECK(f.selected() == Names{"d.txt"});
    }
}

TEST_CASE("in the grid the arrows follow the layout, Space marks, typing finds", "[ui][qt][views]") {
    Fixture f;
    for (int i = 1; i <= 30; ++i) {
        write(f.dir / ("f" + std::string(i < 10 ? "0" : "") + std::to_string(i) + ".txt"));
    }
    write(f.dir / "my file.txt");
    f.start();
    f.view(Mode::MediumIcons);
    const int lanes = f.grid().lanes();
    REQUIRE(lanes > 1);
    f.click(0);
    f.key(Qt::Key_Down);
    CHECK(f.focused() == f.tab()->list_model().entry(lanes).name());
    f.key(Qt::Key_Left);
    CHECK(f.focused() == f.tab()->list_model().entry(lanes - 1).name());
    f.key(Qt::Key_End);
    CHECK(f.focused() == "my file.txt");
    f.key(Qt::Key_Home);
    CHECK(f.focused() == "f01.txt");
    f.key(Qt::Key_PageDown);
    CHECK(f.tab()->table()->focused_row() > lanes);
    // Ctrl+arrows move the focus only, Ctrl+Space toggles
    f.click(0);
    f.key(Qt::Key_Right, Qt::ControlModifier);
    f.key(Qt::Key_Space, Qt::ControlModifier);
    CHECK(f.selected() == Names{"f01.txt", "f02.txt"});
    // Space marks, typing a name keeps the marks
    f.click(0);
    f.key(Qt::Key_Space);
    CHECK(f.selected().empty());  // a click selected it; Space toggled it off
    f.key(Qt::Key_Space);
    f.key(Qt::Key_Right);
    f.type("my f");
    CHECK(f.focused() == "my file.txt");
    CHECK(f.selected() == Names{"f01.txt"});  // marks stay while the name is typed
}

TEST_CASE("a right click in the grid selects the item under it, keeps a multi-selection, clears on empty space",
          "[ui][qt][views]") {
    Fixture f;
    for (const char* n : {"a.txt", "b.txt", "c.txt"}) {
        write(f.dir / n);
    }
    f.start();
    f.view(Mode::LargeIcons);
    f.click(0);
    f.click(1, Qt::ControlModifier);
    f.grid().right_press(f.grid().center_of(1));  // on a selected item: nothing changes
    CHECK(f.selected() == Names{"a.txt", "b.txt"});
    f.grid().right_press(f.grid().center_of(2));
    CHECK(f.selected() == Names{"c.txt"});
    f.grid().right_press(f.grid().item_rect(10).center());  // empty space
    CHECK(f.selected().empty());
}

TEST_CASE("the item sizes of a tab come back from the session in the Java format", "[ui][qt][views]") {
    Fixture f;
    write(f.dir / "a.txt");
    f.start();
    f.view(Mode::Tiles);
    f.tab()->set_item_size(1.5);
    f.view(Mode::LargeIcons);
    f.tab()->set_item_size(-0.25);
    f.window->save_session();
    const auto saved = Session::load(f.session_file);
    CHECK(saved->get("left.tab.0.view") == "large-icons");
    CHECK(saved->get("left.tab.0.size") == "large-icons:-0.25,tiles:1.5");
    f.window.reset();
    f.start();
    CHECK(f.tab()->view_mode() == Mode::LargeIcons);
    CHECK(f.grid().icon_px() == view::icon_size(Mode::LargeIcons, -0.25));
    f.view(Mode::Tiles);
    CHECK(f.grid().icon_px() == view::icon_size(Mode::Tiles, 1.5));
}

TEST_CASE("a session written by Java with a damaged size is read as far as it makes sense", "[ui][qt][views]") {
    Fixture f;
    write(f.dir / "a.txt");
    {
        auto s = Session::load(f.session_file);
        s->put("left.tabs", "1");
        s->put("left.tab.0", f.dir.string());
        s->put("left.tab.0.view", "tiles");
        s->put("left.tab.0.size", "tiles:99,large-icons:x,details:2,nonsense");
        s->save();
    }
    f.start();
    CHECK(f.tab()->view_mode() == Mode::Tiles);
    CHECK(f.grid().icon_px() == 320);  // clamped to the limit
    view::SizeSteps expected;
    expected.set(Mode::Tiles, 99);  // clamped to the limit
    CHECK(f.tab()->size_steps() == expected.state());
    CHECK(f.tab()->size_steps().find("details") == std::string::npos);
    CHECK(f.tab()->size_steps().find("large-icons") == std::string::npos);
}

TEST_CASE("an unknown view id in the session means Details", "[ui][qt][views]") {
    Fixture f;
    {
        auto s = Session::load(f.session_file);
        s->put("left.tabs", "1");
        s->put("left.tab.0", f.dir.string());
        s->put("left.tab.0.view", "holographic");
        s->save();
    }
    f.start();
    CHECK(f.tab()->view_mode() == Mode::Details);
    CHECK(f.tab()->grid() == nullptr);
}

// ---- thumbnails in a window ----

namespace {

/// A decoder that answers with a picture whose colour tells the file: names starting with "r" are red, "b" blue.
img::thumbs::Workers::Decoder coloured(std::atomic<int>* count = nullptr) {
    return [count](const fs::path& p, int, std::stop_token) -> std::optional<img::Image> {
        if (count != nullptr) {
            ++*count;
        }
        const std::string name = p.filename().string();
        if (name.rfind("bad", 0) == 0) {
            return std::nullopt;
        }
        std::vector<std::uint8_t> px(4 * 4 * 4, 255);
        for (std::size_t i = 0; i < px.size(); i += 4) {
            const bool red = name[0] == 'r';
            px[i] = red ? 255 : 0;
            px[i + 1] = 0;
            px[i + 2] = red ? 0 : 255;
        }
        return img::Image(std::move(px), 4, 4);
    };
}

QColor center(const QImage* img) {
    return img == nullptr ? QColor() : img->pixelColor(img->width() / 2, img->height() / 2);
}

}  // namespace

TEST_CASE("a thumbnail always belongs to the file it was decoded from, also when the order changes",
          "[ui][qt][views][thumbs]") {
    Fixture f;
    write(f.dir / "red1.png", "1111");
    write(f.dir / "blue1.png", "2222");
    write(f.dir / "red2.png", "3333");
    f.start();
    f.window->services().thumbnails.set_decoder(coloured());
    f.view(Mode::LargeIcons);
    auto check = [&] {
        for (int row = 0; row < 3; ++row) {
            const std::string name = f.tab()->list_model().entry(row).name();
            REQUIRE(wait_for([&] { return f.grid().thumbnail(row) != nullptr; }));
            CHECK(center(f.grid().thumbnail(row)) == (name[0] == 'r' ? QColor(255, 0, 0) : QColor(0, 0, 255)));
        }
    };
    check();
    f.tab()->table()->sort_by(columns::Column::Name, false);  // another order: rows reused for other files
    f.wait_idle();
    check();
}

TEST_CASE("pictures load at fixed sizes: sizes within one load size decode nothing again", "[ui][qt][views][thumbs]") {
    Fixture f;
    write(f.dir / "red.png", "1111");
    f.start();
    std::atomic<int> decodes{0};
    f.window->services().thumbnails.set_decoder(coloured(&decodes));
    f.view(Mode::LargeIcons);  // 96 px: loads at 96
    REQUIRE(wait_for([&] { return f.grid().thumbnail(0) != nullptr; }));
    CHECK(decodes == 1);
    for (const double steps : {0.2, 0.5, 0.9}) {  // 100 .. 120 px: loads at 128
        f.tab()->set_item_size(steps);
        REQUIRE(f.grid().icon_px() > 96);
        REQUIRE(wait_for([&] { return f.grid().thumbnail(0) != nullptr; }));
    }
    CHECK(decodes == 2);  // one more, for 128; not one per pixel size
    f.tab()->set_item_size(0.7);
    f.tab()->set_item_size(0.6);
    f.wait_idle();
    CHECK(decodes == 2);
    // the small views show the type icon and ask for nothing
    f.view(Mode::SmallIcons);
    CHECK(f.grid().thumbnail(0) == nullptr);
}

TEST_CASE("a file without a picture is not decoded again until it changes", "[ui][qt][views][thumbs]") {
    Fixture f;
    write(f.dir / "bad.png", "1111");
    f.start();
    std::atomic<int> decodes{0};
    f.window->services().thumbnails.set_decoder(coloured(&decodes));
    f.view(Mode::LargeIcons);
    const FileEntry e = f.tab()->list_model().entry(0);
    REQUIRE(wait_for([&] { return f.window->services().thumbnails.failed(e, 96); }));
    CHECK(decodes == 1);
    f.tab()->refresh();
    f.wait_idle();
    f.view(Mode::Details);
    f.view(Mode::LargeIcons);
    f.wait_idle();
    CHECK(decodes == 1);  // the same file version at the same load size
    CHECK(f.grid().thumbnail(0) == nullptr);
    // a new version of the file (other size) is tried again
    write(f.dir / "bad.png", "11111111");
    f.tab()->refresh();
    REQUIRE(wait_for([&] { return decodes == 2; }));
}

TEST_CASE("a picture whose header lies about its size shows the type icon and costs no memory",
          "[ui][qt][views][thumbs]") {
    Fixture f;
    write_bytes(f.dir / "bomb.png", fixtures::png_claiming(60000, 60000));
    write(f.dir / "plain.txt");
    f.start();
    f.view(Mode::LargeIcons);  // the real decoder
    const FileEntry e = f.tab()->list_model().entry(0);
    REQUIRE(e.name() == "bomb.png");
    REQUIRE(wait_for([&] { return f.window->services().thumbnails.failed(e, 96); }));
    CHECK(f.grid().thumbnail(0) == nullptr);
    CHECK(f.window->services().thumbnails.cached() == 0);
}

TEST_CASE("a big folder costs the grid only what is in view", "[ui][qt][views]") {
    Fixture f;
    for (int i = 0; i < 20000; ++i) {
        write(f.dir / ("file" + std::to_string(i) + ".txt"), "");
    }
    f.start();
    REQUIRE(wait_for([&] { return f.tab()->list_model().rowCount() == 20000; }, 30000));
    f.view(Mode::LargeIcons);
    CHECK(f.grid().visible_indices().size() < 80);
    QElapsedTimer t;
    t.start();
    for (int i = 0; i < 20; ++i) {
        f.grid().scroll_bar()->setValue(f.grid().scroll_bar()->value() + 5000);
        QCoreApplication::processEvents();
        const QPixmap shot = f.grid().grab();
    }
    CHECK(t.elapsed() < 5000);
    CHECK(f.grid().visible_indices().size() < 80);
    f.view(Mode::List);  // measures only the roughly widest names
    t.restart();
    f.grid().scroll_bar()->setValue(f.grid().scroll_bar()->maximum());
    const QPixmap shot = f.grid().grab();
    CHECK(t.elapsed() < 3000);
}

// ---- drops in the grid ----

TEST_CASE("dragging over the grid marks the folder under it, refuses a folder on itself, accepts empty space",
          "[ui][qt][views][dnd]") {
    Fixture f;
    fs::create_directories(f.dir / "into");
    fs::create_directories(f.dir / "other");
    write(f.dir / "a.txt");
    f.start();
    f.view(Mode::LargeIcons);
    f.grid().set_drop_handling([&] { return f.dir; }, [](const std::vector<fs::path>&, const fs::path&) {});
    const int into = 0;  // folders first: into, other, a.txt
    REQUIRE(f.tab()->list_model().entry(into).name() == "into");
    const auto drag_over = [&](const std::vector<fs::path>& files, const QPoint& pos) {
        std::unique_ptr<QMimeData> mime(ui::drag::make_mime(files));
        const Qt::DropActions actions = Qt::MoveAction | Qt::CopyAction;
        QDragEnterEvent enter(pos, actions, mime.get(), Qt::LeftButton, {});  // what the platform does: enter, then move
        enter.ignore();
        QCoreApplication::sendEvent(&f.grid(), &enter);
        QDragMoveEvent move(pos, actions, mime.get(), Qt::LeftButton, {});
        move.ignore();
        QCoreApplication::sendEvent(&f.grid(), &move);
        return move.isAccepted();
    };
    // positive control: a file over a folder is accepted and the folder is marked
    CHECK(drag_over({f.dir / "a.txt"}, f.grid().center_of(into)));
    CHECK(f.grid().drop_index() == into);
    // a folder over itself is refused (and over its own slot nothing is marked)
    CHECK_FALSE(drag_over({f.dir / "into"}, f.grid().center_of(into)));
    CHECK(f.grid().drop_index() == -1);
    // empty space: the tab's folder, unless the files are in it already
    CHECK(drag_over({f.dir / "other" / "x"}, f.grid().item_rect(20).center()));
    CHECK(f.grid().drop_index() == -1);
    CHECK_FALSE(drag_over({f.dir / "a.txt"}, f.grid().item_rect(20).center()));
}

TEST_CASE("a grid nobody sees asks for no thumbnails and gives up the queued ones", "[ui][qt][views][thumbs]") {
    Fixture f;
    for (int i = 0; i < 12; ++i) {
        write(f.dir / ("red" + std::to_string(i) + ".png"), "1111");
    }
    fs::create_directories(f.dir / "other");
    for (int i = 0; i < 12; ++i) {
        write(f.dir / "other" / ("red" + std::to_string(i) + ".png"), "2222");
    }
    f.start();
    auto& thumbs = f.window->services().thumbnails;
    // a decoder held shut: what is queued stays queued
    const auto gate = std::make_shared<std::atomic<bool>>(false);
    const auto count = std::make_shared<std::atomic<int>>(0);
    thumbs.set_decoder([gate, count](const fs::path&, int, std::stop_token stop) -> std::optional<img::Image> {
        ++*count;
        while (!*gate && !stop.stop_requested()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        return std::nullopt;
    });
    f.view(Mode::LargeIcons);
    REQUIRE(wait_for([&] { return count->load() > 0; }));
    CHECK(thumbs.waiting() > 0);
    SECTION("switching to Details drops the queue") {
        f.view(Mode::Details);
        CHECK(thumbs.waiting() == 0);
        const int before = count->load();
        f.show(f.dir / "other");  // browsing in Details decodes nothing for the hidden grid
        f.tab()->refresh();
        f.wait_idle();
        CHECK(thumbs.waiting() == 0);
        CHECK(thumbs.decodes().size() <= static_cast<std::size_t>(before) + 0);
        // shown again, it asks again: a picture comes (the gate is open and the decoder answers with one)
        *gate = true;
        thumbs.set_decoder(coloured());
        f.view(Mode::LargeIcons);
        REQUIRE(wait_for([&] { return f.grid().thumbnail(0) != nullptr; }));
    }
    SECTION("a background tab asks for nothing") {
        f.window->left().new_tab(f.dir / "other", true);  // another tab shown: the first one's grid is hidden
        f.wait_idle();
        CHECK(thumbs.waiting() <= 12);  // only the new tab's own (it opens in the icon view)
        f.window->left().select_tab(f.window->left().tabs()[0]);
        f.wait_idle();
        const std::size_t shown = thumbs.waiting() + thumbs.running();
        CHECK(shown > 0);  // the tab shown again asks again
        f.window->left().select_tab(f.window->left().tabs()[1]);
        f.window->left().tabs()[0]->refresh();
        f.wait_idle();
        CHECK(thumbs.waiting() + thumbs.running() <= shown + 12);
    }
    *gate = true;
}

TEST_CASE("Ctrl+Shift+1..8 pick the views as shortcuts, from any focus, and nothing else does", "[ui][qt][views]") {
    Fixture f;
    write(f.dir / "a.txt");
    f.start();
    f.tab()->focus_table();
    const Qt::KeyboardModifiers cs = Qt::ControlModifier | Qt::ShiftModifier;
    // through the window system, so Qt's shortcut map sees the events; the offscreen platform has no keyboard layout, so
    // this covers the actions only (layouts with symbols on the Shift level rely on Qt's key mapper, unchecked here)
    f.key(Qt::Key_2, cs);
    CHECK(f.tab()->view_mode() == Mode::LargeIcons);
    f.key(Qt::Key_7, cs);
    CHECK(f.tab()->view_mode() == Mode::Tiles);
    f.key(Qt::Key_8, cs);
    CHECK(f.tab()->view_mode() == Mode::Content);
    // from a text field too, as in Java
    f.tab()->focus_filter();
    f.key(Qt::Key_5, cs);
    CHECK(f.tab()->view_mode() == Mode::List);
    CHECK(f.tab()->filter()->text().isEmpty());
    f.tab()->focus_table();

    SECTION("a layout with the digits on the Shift level (AZERTY) delivers Key_1 with no shortcut match") {
        // the shortcut map matches nothing there (the offscreen one would match Key_1): switch the actions off, and send
        // the event straight to the focus widget, as it arrives once nothing matched
        for (QAction* a : f.window->findChildren<QAction*>()) {
            if (a->objectName().startsWith(QStringLiteral("view-shortcut-"))) {
                a->setEnabled(false);
            }
        }
        for (int i = 0; i < 8; ++i) {
            QKeyEvent e(QEvent::KeyPress, Qt::Key_1 + i, cs, QString::number(i + 1));
            QCoreApplication::sendEvent(QApplication::focusWidget(), &e);
            QCoreApplication::processEvents();
            CHECK(f.tab()->view_mode() == view::kAll[static_cast<std::size_t>(i)]);
        }
        QKeyEvent alt(QEvent::KeyPress, Qt::Key_1, cs | Qt::AltModifier, "1");  // Alt is something else
        QCoreApplication::sendEvent(QApplication::focusWidget(), &alt);
        CHECK(f.tab()->view_mode() == Mode::Content);
        QKeyEvent nine(QEvent::KeyPress, Qt::Key_9, cs, "9");
        QCoreApplication::sendEvent(QApplication::focusWidget(), &nine);
        CHECK(f.tab()->view_mode() == Mode::Content);
    }
    SECTION("modifier-only presses switch nothing") {
        for (const Qt::Key k : {Qt::Key_Shift, Qt::Key_Control, Qt::Key_Meta, Qt::Key_Alt}) {
            f.key(k, cs);
            CHECK(f.tab()->view_mode() == Mode::List);
        }
    }
    SECTION("letters and other keys with Ctrl+Shift switch nothing (Caps Lock or not)") {
        for (const Qt::Key k : {Qt::Key_A, Qt::Key_F, Qt::Key_H, Qt::Key_Space, Qt::Key_Backspace, Qt::Key_F6, Qt::Key_9, Qt::Key_0}) {
            f.key(k, cs);
            CHECK(f.tab()->view_mode() == Mode::List);
        }
    }
    SECTION("without Shift or Ctrl the digits do nothing to the view") {
        f.key(Qt::Key_3, Qt::ControlModifier);
        f.key(Qt::Key_3, Qt::ShiftModifier);
        CHECK(f.tab()->view_mode() == Mode::List);
    }
}

// ---- UIB-4: a refresh during a press or a box selection ----

namespace {

/// A mouse event with the buttons held (QTest::mouseMove carries none).
void send_mouse(QWidget* w, QEvent::Type type, QPoint pos, Qt::MouseButtons buttons, Qt::KeyboardModifiers mods = {}) {
    QMouseEvent e(type, QPointF(pos), w->mapToGlobal(QPointF(pos)), Qt::LeftButton, buttons, mods);
    QCoreApplication::sendEvent(w, &e);
}

/// What a refresh does to the model: a new set of entries, in one reset ("a.txt" gone, "e.txt" new).
void refresh_without_a(Fixture& f) {
    std::vector<FileEntry> entries;
    for (const char* n : {"b.txt", "c.txt", "d.txt", "e.txt"}) {
        entries.push_back(FileEntry::read(f.dir / n));
    }
    f.tab()->list_model().set_entries(std::move(entries));
}

}  // namespace

TEST_CASE("a refresh during a press in the grid: the release selects no other file", "[ui][qt][views]") {
    Fixture f;
    for (const char* n : {"a.txt", "b.txt", "c.txt", "d.txt"}) {
        write(f.dir / n);
    }
    f.start();
    f.view(Mode::LargeIcons);
    f.click(0);
    f.click(1, Qt::ControlModifier);  // a and b: a press on b keeps them for a drag, the release selects b alone
    const QPoint at = f.grid().center_of(1);
    send_mouse(&f.grid(), QEvent::MouseButtonPress, at, Qt::LeftButton);
    refresh_without_a(f);  // row 1 is c.txt now
    send_mouse(&f.grid(), QEvent::MouseButtonRelease, at, Qt::NoButton);
    QCoreApplication::processEvents();
    for (const std::string& name : f.selected()) {
        CHECK(name != "c.txt");  // the row number from before the refresh means another file
    }
}

TEST_CASE("a refresh during a box selection keeps the files it started from, not their row numbers",
          "[ui][qt][views]") {
    Fixture f;
    for (const char* n : {"a.txt", "b.txt", "c.txt", "d.txt"}) {
        write(f.dir / n);
    }
    f.start();

    SECTION("in the grid") {
        f.view(Mode::LargeIcons);
        f.click(3);  // d.txt
        const QPoint empty = f.grid().item_rect(10).center();
        send_mouse(&f.grid(), QEvent::MouseButtonPress, empty, Qt::LeftButton, Qt::ControlModifier);
        refresh_without_a(f);  // d.txt moves to row 2; row 3 is e.txt
        send_mouse(&f.grid(), QEvent::MouseMove, empty + QPoint(20, 20), Qt::LeftButton, Qt::ControlModifier);
        send_mouse(&f.grid(), QEvent::MouseButtonRelease, empty + QPoint(20, 20), Qt::NoButton, Qt::ControlModifier);
        QCoreApplication::processEvents();
        CHECK(f.selected() == Names{"d.txt"});
    }
    SECTION("in Details") {
        f.view(Mode::Details);
        ui::FileTable* table = f.tab()->table();
        table->select_only(3);  // d.txt
        QWidget* vp = table->viewport();
        const QPoint empty(vp->width() / 2, vp->height() - 20);  // below the rows
        REQUIRE(!table->indexAt(empty).isValid());
        send_mouse(vp, QEvent::MouseButtonPress, empty, Qt::LeftButton, Qt::ControlModifier);
        refresh_without_a(f);
        send_mouse(vp, QEvent::MouseMove, empty + QPoint(10, -10), Qt::LeftButton, Qt::ControlModifier);
        send_mouse(vp, QEvent::MouseButtonRelease, empty + QPoint(10, -10), Qt::NoButton, Qt::ControlModifier);
        QCoreApplication::processEvents();
        CHECK(f.selected() == Names{"d.txt"});
    }
}

// ---- UIB-5, UIB-7: what the thumbnail cache keeps ----

TEST_CASE("thumbnails are kept premultiplied, and the files without a picture are a bounded list",
          "[ui][qt][views][thumbs]") {
    testing::qt_app();
    TempDir tmp;
    QueueDispatcher ui;
    ui::Thumbnails thumbs(ui);
    thumbs.set_decoder([](const fs::path& p, int, std::stop_token) -> std::optional<img::Image> {
        if (p.filename().string().rfind("bad", 0) == 0) {
            return std::nullopt;
        }
        // half-transparent red: 128 alpha
        // spelled out: GCC 13's -O2 stringop-overflow misfires on insert() of a braced list in a loop
        std::vector<std::uint8_t> px{255, 0, 0, 128, 255, 0, 0, 128, 255, 0, 0, 128, 255, 0, 0, 128};
        return img::Image(std::move(px), 2, 2);
    });
    thumbs.set_failed_limit_for_tests(3);
    std::vector<FileEntry> entries;
    for (const char* n : {"good.png", "bad0.png", "bad1.png", "bad2.png", "bad3.png", "bad4.png"}) {
        write(tmp.path() / n, "1111");
        entries.push_back(FileEntry::read(tmp.path() / n));
    }
    int owner = 0;
    thumbs.want(&owner, entries, 96, [] {});
    REQUIRE(ui.run_until([&] { return thumbs.find(entries[0], 96) != nullptr && thumbs.running() == 0 &&
                                      thumbs.waiting() == 0 && thumbs.decodes().size() == entries.size(); },
                         std::chrono::seconds(10)));
    ui.run_pending();

    // UIB-5: painted as it is, not converted on every paint
    const QImage* image = thumbs.find(entries[0], 96);
    CHECK(image->format() == QImage::Format_ARGB32_Premultiplied);
    const QColor c = image->pixelColor(0, 0);
    CHECK(c.red() >= 254);
    CHECK(c.alpha() == 128);
    CHECK(c.green() == 0);

    // UIB-7: five files without a picture, a list of at most three
    CHECK(thumbs.failed_count() <= 3);
    CHECK(thumbs.failed_count() >= 1);
    thumbs.forget(&owner);
}

TEST_CASE("the macOS keys: Cmd+Down opens, Cmd+Up goes up, only on macOS", "[ui][qt][keys]") {
    // Java's MainWindow.onKey (mac && shortcut && DOWN / UP); Qt's Control is the Cmd key on macOS
    Fixture f;
    write(f.dir / "sub" / "inner.txt");
    f.start();
    struct Reset {
        ~Reset() { ui::MainWindow::set_mac_keys_for_tests(std::nullopt); }
    } reset;

    ui::MainWindow::set_mac_keys_for_tests(false);
    f.tab()->focus_table();
    f.type("s");
    REQUIRE(f.selected() == Names{"sub"});
    f.key(Qt::Key_Down, Qt::ControlModifier);
    f.wait_idle();
    CHECK(f.tab()->current_dir() == f.dir);  // elsewhere Ctrl+Down opens nothing

    ui::MainWindow::set_mac_keys_for_tests(true);
    f.key(Qt::Key_Down, Qt::ControlModifier);
    REQUIRE(wait_for([&] { return f.tab()->current_dir() == f.dir / "sub" && !f.tab()->navigating(); }));
    f.wait_idle();
    f.key(Qt::Key_Up, Qt::ControlModifier);
    REQUIRE(wait_for([&] { return f.tab()->current_dir() == f.dir && !f.tab()->navigating(); }));
}

TEST_CASE("the macOS keys: the Ctrl key moves the focus and marks, as Ctrl does in Explorer", "[ui][qt][keys]") {
    // Cmd+arrows are Finder's keys, so Explorer's Ctrl+arrows and Ctrl+Space are on the Mac's Ctrl key (Qt's Meta)
    Fixture f;
    write(f.dir / "a.txt");
    write(f.dir / "b.txt");
    write(f.dir / "c.txt");
    f.start();
    struct Reset {
        ~Reset() { ui::MainWindow::set_mac_keys_for_tests(std::nullopt); }
    } reset;
    ui::MainWindow::set_mac_keys_for_tests(true);
    f.tab()->focus_table();
    f.type("a");
    REQUIRE(f.selected() == Names{"a.txt"});
    f.key(Qt::Key_Down, Qt::MetaModifier);
    CHECK(f.selected() == Names{"a.txt"});  // only the focus moved
    f.key(Qt::Key_Space, Qt::MetaModifier);
    CHECK(f.selected() == Names{"a.txt", "b.txt"});

    f.view(Mode::List);  // the grid too
    f.key(Qt::Key_Down, Qt::MetaModifier);
    f.key(Qt::Key_Space, Qt::MetaModifier);
    CHECK(f.selected() == Names{"a.txt", "b.txt", "c.txt"});
}

TEST_CASE("the Details columns fit a narrower list and grow back to their saved widths (C++ only)",
          "[ui][qt][views]") {
    using columns::Column;
    Fixture f;
    write(f.dir / "a.txt");
    f.start();
    ui::FileTable& table = *f.tab()->table();
    const std::vector<Column> shown{Column::Name, Column::Size, Column::Type, Column::Modified};
    REQUIRE(table.shown_columns() == shown);
    const auto saved = [&] {
        std::vector<int> out;
        for (Column c : shown) {
            out.push_back(table.layout().width[static_cast<std::size_t>(columns::index(c))]);
        }
        return out;
    };
    const auto showing = [&] {
        std::vector<int> out;
        for (Column c : shown) {
            out.push_back(table.column_width(c));
        }
        return out;
    };
    const std::vector<int> defaults{300, 95, 140, 165};
    REQUIRE(saved() == defaults);

    // Wide: the saved widths.
    f.window->resize(1600, 700);
    REQUIRE(wait_for([&] { return table.viewport()->width() > 700; }));
    f.wait_idle();
    CHECK(showing() == defaults);

    // Narrower than the columns: Name gives up width first, nothing scrolls sideways, nothing is saved.
    f.window->resize(560, 700);
    REQUIRE(wait_for([&] { return table.viewport()->width() < 700; }));
    f.wait_idle();
    const int width = table.viewport()->width();
    CHECK(showing() == columns::fit(defaults, 0, width));
    CHECK(table.column_width(Column::Name) < 300);
    if (width >= columns::kFitMinName + 3 * columns::kFitMinOther) {
        CHECK(table.horizontalScrollBar()->maximum() == 0);
    }
    CHECK(saved() == defaults);

    // A column the user drags keeps that width (saved) until the list is resized; the list may scroll sideways.
    table.horizontalHeader()->resizeSection(columns::index(Column::Size), 400);
    f.wait_idle();
    CHECK(table.column_width(Column::Size) == 400);
    CHECK(table.layout().width[static_cast<std::size_t>(columns::index(Column::Size))] == 400);
    CHECK(table.horizontalScrollBar()->maximum() > 0);

    // Wide again: back to the saved widths, the dragged one included.
    f.window->resize(1600, 700);
    REQUIRE(wait_for([&] { return table.viewport()->width() > 1000; }));
    f.wait_idle();
    CHECK(showing() == std::vector<int>{300, 400, 140, 165});
}
