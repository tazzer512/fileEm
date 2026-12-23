// The preview (M12): the zoom arithmetic, and the pane, its window and the docking inside a real main window.
// The scenarios in spec/features/ui/preview.feature drive the same code; these pin the details and the regressions
// (a late decode, switching off while loading, focus back to the file list, the session on closing).
#include <QApplication>
#include <QCloseEvent>
#include <QCoreApplication>
#include <QDialog>
#include <QWindow>
#include <QElapsedTimer>
#include <QFontInfo>
#include <QKeyEvent>
#include <QLabel>
#include <QPlatformSurfaceEvent>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPdfView>
#include <QPlainTextEdit>
#include <QTextDocument>
#include <QPointer>
#include <QWheelEvent>
#include <QSet>
#include <QMenu>
#include <QCheckBox>
#include <QComboBox>
#include <QHeaderView>
#include <QTest>
#include <QTreeWidget>
#include <QBuffer>
#include <QTextBlock>
#include <QTextCursor>
#include <QPushButton>
#include <QTextBrowser>
#include <QAudioDevice>
#include <QMediaDevices>
#include <QMediaPlayer>
#include <QSlider>
#include <QToolButton>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <thread>

#include "../fixtures/fixtures_qt.h"
#include "core/fs_util.h"
#include "core/model3mf.h"
#include "core/preview_text.h"
#include "core/preview_lines.h"
#include "core/preview_zoom.h"
#include "core/session.h"
#include "qt_app.h"
#include "temp_dir.h"
#include "ui/archive_view.h"
#include "ui/dialogs.h"
#include "ui/explorer_side.h"
#include "ui/themes.h"
#include "ui/keep_above.h"
#include "ui/main_window.h"
#include "ui/properties_window.h"
#include "ui/preview_window.h"
#include "ui/mdi.h"
#include "ui/model_view.h"
#include "img/tracker.h"
#include "ui/audio_view.h"
#include "ui/module_player.h"
#include "ui/spectrum_view.h"
#include "ui/video_view.h"

#include <sys/stat.h>
#include <unistd.h>

using namespace fileem;
using fileem::testing::TempDir;
using ui::PreviewPane;
namespace fs = std::filesystem;
namespace pv = fileem::preview_view;

TEST_CASE("the zoom never leaves its limits and a fitted picture is never enlarged", "[preview]") {
    CHECK(pv::clamp_zoom(100) == pv::MAX_ZOOM);
    CHECK(pv::clamp_zoom(0.0001) == pv::MIN_ZOOM);
    CHECK(pv::clamp_zoom(1) == 1);
    CHECK(pv::step_zoom(1, true) == 1.25);
    CHECK(pv::step_zoom(1.25, false) == 1);
    CHECK(pv::step_zoom(pv::MAX_ZOOM, true) == pv::MAX_ZOOM);
    CHECK(pv::fit_zoom(20, 10, 500, 400) == 1);        // a small picture stays at 100%
    CHECK(pv::fit_zoom(2000, 1500, 500, 300) == 0.2);  // the height decides
    CHECK(pv::fit_zoom(2000, 1500, 400, 3000) == 0.2);
    CHECK(pv::fit_zoom(100, 100, 0, 0) == 0.01);       // a pane without a size still gives a usable number
    CHECK(pv::fit_zoom(0, 0, 100, 100) == 1);
}

// UIB-2: the title's tooltip showed a file named "<b>x" as markup ("<img src=...>" loads a local picture).
TEST_CASE("the preview title's tooltip shows the file name as it is", "[preview][ui]") {
    testing::qt_app();
    PreviewPane pane;
    const QString name = QStringLiteral("<img src=x> & <b>x.txt");
    pane.set_title(name);
    auto* title = pane.findChild<QLabel*>(QStringLiteral("preview-title"));
    REQUIRE(title != nullptr);
    CHECK(title->text() == name);
    CHECK(testing::tooltip_shows(title->toolTip()) == name);
}

TEST_CASE("pictures are decoded at the preview's sizes", "[preview]") {
    CHECK(pv::decode_side(preview::Kind::Image) == 4096);
    CHECK(pv::decode_side(preview::Kind::Raw) == 4096);
    CHECK(pv::decode_side(preview::Kind::Psd) == 2048);
    CHECK(pv::decode_side(preview::Kind::ImageIo) == 2048);
}

TEST_CASE("the messages name the file, its type and size, and the reason", "[preview]") {
    CHECK(pv::info_message("a.psd", "PSD File", 1536, false, "No preview.") == "a.psd\nPSD File\n1.50 KB\n\nNo preview.");
    CHECK(pv::info_message("sub", "Folder", -1, true, "x") == "sub\nFolder\n\nx");
    CHECK(pv::no_picture_reason(preview::Kind::Raw) == "This raw file has no embedded preview to show.");
    CHECK(pv::no_picture_reason(preview::Kind::Psd) == "No preview available for this Photoshop file.");
    CHECK(pv::no_picture_reason(preview::Kind::Image) == "Cannot show this image.");
    CHECK(pv::truncated_note().find("256 KB") != std::string::npos);
}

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

/// Puts the hook back when a test ends (the hook is process-wide).
struct HookGuard {
    ~HookGuard() { ui::PreviewWindow::set_load_hook(nullptr); }
};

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
    ~Fixture() {
        ui::PreviewWindow::set_load_hook(nullptr);
        ui::PreviewWindow::set_whole_text_limits_for_tests(0, 0);
        ui::PreviewWindow::hold_pieces_for_tests(false);
        ui::PreviewWindow::set_free_memory_for_tests(0);
        ui::PreviewWindow::record_loads_for_tests(false);
    }
    void start() {
        ui::PreviewWindow::record_loads_for_tests(true);
        window = std::make_unique<ui::MainWindow>(Session::load(session_file));
        window->resize(1000, 700);
        window->show();
        window->activateWindow();
        show(dir);
    }
    ui::FileTab* tab() { return window->tab(); }
    ui::PreviewWindow& preview() { return window->preview(); }
    PreviewPane& pane() { return preview().pane(); }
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
    void select(const std::string& name) {
        for (int r = 0; r < tab()->list_model().rowCount(); ++r) {
            if (tab()->list_model().entry(r).name() == name) {
                tab()->table()->select_only(r);
                return;
            }
        }
        FAIL("no row " << name);
    }
    /// Waits until the settle passed and the content of the wanted file arrived.
    bool settled() {
        return wait_for([&] { return !preview().settling() && !preview().loading(); });
    }
    void on() {
        preview().set_enabled(true);
        REQUIRE(wait_for([&] { return preview().isVisible(); }));
    }
    void key(Qt::Key key, QWidget* in, Qt::KeyboardModifiers mods = {}) {
        QTest::keyClick(in->windowHandle(), key, mods);
        QCoreApplication::processEvents();
    }
};

}  // namespace

TEST_CASE("selection changes within the settle time load only the last file", "[ui][qt][preview]") {
    Fixture f;
    for (const char* n : {"a.txt", "b.txt", "c.txt"}) {
        write(f.dir / n, n);
    }
    f.start();
    f.on();
    for (const char* n : {"a.txt", "b.txt", "c.txt"}) {
        f.select(n);  // no event loop in between
    }
    REQUIRE(f.preview().settling());
    REQUIRE(f.settled());
    CHECK(f.pane().text().toStdString() == "c.txt");
    CHECK(f.preview().loads() == std::vector<fs::path>{f.dir / "c.txt"});
}

// UIB-7: the log of loads is a test hook; the app kept every file it ever previewed in it.
TEST_CASE("the preview keeps no log of its loads unless a test asks for one", "[ui][qt][preview]") {
    Fixture f;
    for (const char* n : {"a.txt", "b.txt"}) {
        write(f.dir / n, n);
    }
    f.start();
    ui::PreviewWindow::record_loads_for_tests(false);  // as in the app
    f.on();
    for (const char* n : {"a.txt", "b.txt"}) {
        f.select(n);
        REQUIRE(f.settled());
    }
    CHECK(f.pane().text().toStdString() == "b.txt");
    CHECK(f.preview().loads().empty());
}

TEST_CASE("a decode that comes back late never replaces what is shown", "[ui][qt][preview]") {
    Fixture f;
    write(f.dir / "slow.txt", "slow");
    write(f.dir / "fast.txt", "fast");
    f.start();
    f.on();
    std::atomic<bool> release{false};
    std::atomic<bool> entered{false};
    HookGuard guard;
    // a decode that ignores the stop request, like a reader inside a long system call
    ui::PreviewWindow::set_load_hook([&](const fs::path& p, const std::stop_token&) {
        if (p.filename() == "slow.txt") {
            entered = true;
            while (!release) {
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
            }
        }
    });
    f.select("slow.txt");
    REQUIRE(wait_for([&] { return entered.load(); }));
    f.select("fast.txt");
    REQUIRE(wait_for([&] { return f.pane().text().toStdString() == "fast"; }));
    release = true;
    // give the late result every chance to arrive
    for (int i = 0; i < 20; ++i) {
        QTest::qWait(10);
    }
    CHECK(f.pane().text().toStdString() == "fast");
    CHECK(f.preview().shown()->name() == "fast.txt");
}

TEST_CASE("switching the preview off while it loads drops the result, and switching on shows the file", "[ui][qt][preview]") {
    Fixture f;
    write(f.dir / "a.txt", "alpha");
    f.start();
    std::atomic<bool> release{false};
    std::atomic<bool> entered{false};
    HookGuard guard;
    ui::PreviewWindow::set_load_hook([&](const fs::path&, const std::stop_token&) {
        entered = true;
        while (!release) {
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
    });
    f.on();
    f.select("a.txt");
    REQUIRE(wait_for([&] { return entered.load(); }));
    f.preview().set_enabled(false);
    release = true;
    for (int i = 0; i < 20; ++i) {
        QTest::qWait(10);
    }
    CHECK(f.pane().content() == PreviewPane::Content::Message);  // the result of the load that was switched off
    CHECK_FALSE(f.preview().isVisible());
    ui::PreviewWindow::set_load_hook(nullptr);
    f.preview().set_enabled(true);  // the same file again: it must load, not stay on "Loading..."
    REQUIRE(wait_for([&] { return f.pane().text().toStdString() == "alpha"; }));
}

TEST_CASE("closing the window with a load in flight leaves nothing for the load to touch", "[ui][qt][preview]") {
    Fixture f;
    write(f.dir / "a.txt", "alpha");
    f.start();
    std::atomic<bool> entered{false};
    HookGuard guard;
    // the decode waits for the stop request the destructor sends; it never reads the window
    ui::PreviewWindow::set_load_hook([&](const fs::path&, const std::stop_token& stop) {
        entered = true;
        while (!stop.stop_requested()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
    });
    f.on();
    f.select("a.txt");
    REQUIRE(wait_for([&] { return entered.load(); }));
    f.window.reset();  // under ASan: a read of the destroyed window in the job is reported
    SUCCEED();
}

TEST_CASE("a picture whose header promises gigabytes is refused, not allocated", "[ui][qt][preview]") {
    Fixture f;
    write_bytes(f.dir / "lie.png", fixtures::png_claiming(60000, 60000));
    f.start();
    f.on();
    f.select("lie.png");
    REQUIRE(wait_for([&] {
        return f.pane().content() == PreviewPane::Content::Message &&
               f.pane().message().contains(QStringLiteral("Cannot show this image"));
    }));
    CHECK(f.pane().message().contains(QStringLiteral("lie.png")));
}

TEST_CASE("text: Latin-1, binary and unreadable files", "[ui][qt][preview]") {
    Fixture f;
    write(f.dir / "latin.txt", std::string("caf\xE9"));  // not UTF-8
    write(f.dir / "bin.dat", std::string("\0\1\2\3", 4));
    write(f.dir / "locked.txt", "secret");
    std::error_code ec;
    fs::permissions(f.dir / "locked.txt", fs::perms::none, ec);
    f.start();
    f.on();
    f.select("latin.txt");
    REQUIRE(wait_for([&] { return f.pane().text() == QString::fromUtf8("caf\xC3\xA9"); }));
    f.select("bin.dat");
    REQUIRE(wait_for([&] { return f.pane().message().contains(QStringLiteral("No preview available")); }));
    if (!ec && ::geteuid() != 0) {
        f.select("locked.txt");
        REQUIRE(wait_for([&] { return f.pane().message().contains(QStringLiteral("Cannot read this file")); }));
    }
    fs::permissions(f.dir / "locked.txt", fs::perms::owner_all, ec);
}

TEST_CASE("an image fits again when the pane is resized, until the user zooms", "[ui][qt][preview]") {
    Fixture f;
    write_bytes(f.dir / "big.png", fixtures::png(2000, 1500, 1, 2, 3));
    f.start();
    f.on();
    f.preview().resize(500, 500);
    f.select("big.png");
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Image; }));
    wait_for([] { return false; }, 50);
    const double small = f.pane().zoom();
    f.preview().resize(900, 800);
    REQUIRE(wait_for([&] { return f.pane().zoom() > small * 1.2; }));
    CHECK(f.pane().fitting());
    f.pane().zoom_by(1.25);
    CHECK_FALSE(f.pane().fitting());
    const double manual = f.pane().zoom();
    f.preview().resize(500, 500);
    QTest::qWait(30);
    CHECK(f.pane().zoom() == manual);
    for (int i = 0; i < 40; ++i) {
        f.pane().zoom_by(1.25);
    }
    CHECK(f.pane().zoom() == pv::MAX_ZOOM);
    for (int i = 0; i < 80; ++i) {
        f.pane().zoom_by(0.8);
    }
    CHECK(f.pane().zoom() == pv::MIN_ZOOM);
}

TEST_CASE("dragging the picture pans it", "[ui][qt][preview]") {
    Fixture f;
    write_bytes(f.dir / "big.png", fixtures::png(2000, 1500, 1, 2, 3));
    f.start();
    f.on();
    f.select("big.png");
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Image; }));
    f.pane().set_zoom(1);
    QWidget* canvas = f.pane().findChild<QWidget*>(QStringLiteral("preview-canvas"));
    REQUIRE(canvas != nullptr);
    REQUIRE(f.pane().h_bar()->maximum() > 100);
    CHECK(f.pane().h_bar()->value() == 0);
    // a hand's drag from right to left shows what lies to the right
    QTest::mousePress(canvas, Qt::LeftButton, Qt::NoModifier, QPoint(300, 300));
    QMouseEvent move(QEvent::MouseMove, QPointF(250, 280), canvas->mapToGlobal(QPointF(250, 280)), Qt::NoButton,
                     Qt::LeftButton, Qt::NoModifier);
    QCoreApplication::sendEvent(canvas, &move);
    QTest::mouseRelease(canvas, Qt::LeftButton, Qt::NoModifier, QPoint(250, 280));
    CHECK(f.pane().h_bar()->value() == 50);
    CHECK(f.pane().v_bar()->value() == 20);
}

TEST_CASE("showing the window gives the file list the active window back", "[ui][qt][preview]") {
    Fixture f;
    write(f.dir / "a.txt");
    write(f.dir / "b.txt");
    f.start();
    f.select("a.txt");
    f.preview().set_enabled(true);
    REQUIRE(wait_for([&] { return f.preview().isVisible(); }));
    // the keys keep driving the list: the main window, not the preview, is the active one
    REQUIRE(wait_for([&] { return QApplication::activeWindow() == f.window.get(); }));
    f.key(Qt::Key_Down, f.window.get());
    REQUIRE(wait_for([&] { return f.tab()->selected_entries().size() == 1 && f.tab()->selected_entries()[0].name() == "b.txt"; }));
    f.key(Qt::Key_F3, f.window.get());
    CHECK_FALSE(f.preview().enabled());
}

TEST_CASE("keys pressed in the preview window drive the file list, F3 and Escape switch it off", "[ui][qt][preview]") {
    Fixture f;
    write(f.dir / "a.txt");
    write(f.dir / "b.txt");
    f.start();
    f.select("a.txt");
    f.on();
    f.key(Qt::Key_Down, &f.preview());
    REQUIRE(wait_for([&] { return f.tab()->selected_entries().size() == 1 && f.tab()->selected_entries()[0].name() == "b.txt"; }));
    f.key(Qt::Key_Escape, &f.preview());
    CHECK_FALSE(f.preview().enabled());
    f.on();
    f.key(Qt::Key_F3, &f.preview());
    CHECK_FALSE(f.preview().enabled());
}

TEST_CASE("F3 works from a text field too", "[ui][qt][preview]") {
    Fixture f;
    write(f.dir / "a.txt");
    f.start();
    f.tab()->filter()->setFocus();
    REQUIRE(wait_for([&] { return QApplication::focusWidget() == f.tab()->filter(); }));
    f.key(Qt::Key_F3, f.window.get());
    CHECK(f.preview().enabled());
    f.key(Qt::Key_F3, f.window.get());
    CHECK_FALSE(f.preview().enabled());
}

TEST_CASE("the preview follows the active tab and clears when the folder changes", "[ui][qt][preview]") {
    Fixture f;
    write(f.dir / "a.txt", "alpha");
    fs::create_directories(f.dir / "sub");
    write(f.dir / "sub" / "s.txt", "sub text");
    f.start();
    f.on();
    f.select("a.txt");
    REQUIRE(wait_for([&] { return f.pane().text() == QStringLiteral("alpha"); }));
    f.show(f.dir / "sub");
    REQUIRE(wait_for([&] { return f.pane().message().contains(QStringLiteral("Select a file")); }));
    f.select("s.txt");
    REQUIRE(wait_for([&] { return f.pane().text() == QStringLiteral("sub text"); }));
    // a second tab on another folder: the preview shows what that tab selects, and the first tab's again on return
    ui::FileTab* second = f.window->left().new_tab(f.dir, true);
    REQUIRE(wait_for([&] { return second->current_dir() == f.dir && !second->navigating(); }));
    second->table()->select_only(second->list_model().row_of(f.dir / "a.txt"));
    REQUIRE(wait_for([&] { return f.pane().text() == QStringLiteral("alpha"); }));
    f.window->left().select_tab(f.window->left().tabs()[0]);
    REQUIRE(wait_for([&] { return f.pane().text() == QStringLiteral("sub text"); }));
}

TEST_CASE("docking moves the one pane between its window and the main window's splitter", "[ui][qt][preview]") {
    Fixture f;
    write(f.dir / "a.txt", "docked text");
    f.start();
    f.on();
    f.select("a.txt");
    REQUIRE(wait_for([&] { return f.pane().text() == QStringLiteral("docked text"); }));
    PreviewPane* before = &f.pane();
    f.preview().set_docked(true);
    CHECK(f.window->outer_splitter()->indexOf(&f.pane()) == 1);
    CHECK_FALSE(f.preview().isVisible());
    CHECK(f.pane().window() == f.window.get());
    CHECK(f.pane().text() == QStringLiteral("docked text"));  // the same content, not a rebuilt one
    CHECK(&f.pane() == before);
    // the sides keep their width when the window grows (the pane is the fixed one)
    f.window->resize(1300, 700);
    QTest::qWait(30);
    const QList<int> sizes = f.window->outer_splitter()->sizes();
    REQUIRE(sizes.size() == 2);
    CHECK(sizes[0] > sizes[1]);
    f.preview().set_enabled(false);
    CHECK(f.window->outer_splitter()->indexOf(&f.pane()) < 0);
    CHECK(f.window->outer_splitter()->count() == 1);
    f.preview().set_enabled(true);
    CHECK(f.window->outer_splitter()->indexOf(&f.pane()) == 1);  // docked on again
    f.preview().set_docked(false);
    CHECK(f.pane().window() == &f.preview());
    CHECK(f.window->outer_splitter()->count() == 1);
}

TEST_CASE("the divider's place is remembered as a fraction in split.preview", "[ui][qt][preview]") {
    Fixture f;
    write(f.dir / "a.txt");
    f.start();
    f.on();
    f.preview().set_docked(true);
    wait_for([&] { return f.window->outer_splitter()->sizes().size() == 2 && f.window->outer_splitter()->sizes()[1] > 0; });
    wait_for([] { return false; }, 50);
    const int total = f.window->outer_splitter()->width();
    f.window->outer_splitter()->setSizes({total * 3 / 5, total - total * 3 / 5});
    f.preview().set_docked(false);  // hides the pane: the fraction goes into the session
    CHECK(f.window->services().session->get_double("split.preview", 0) == Catch::Approx(0.6).margin(0.01));
    f.preview().set_docked(true);
    wait_for([] { return false; }, 50);
    const QList<int> sizes = f.window->outer_splitter()->sizes();
    CHECK(static_cast<double>(sizes[0]) / (sizes[0] + sizes[1]) == Catch::Approx(0.6).margin(0.01));
}

TEST_CASE("closing the main window with the preview on keeps it on in the session", "[ui][qt][preview]") {
    Fixture f;
    write(f.dir / "a.txt");
    f.start();
    f.on();
    f.preview().resize(640, 410);
    QTest::qWait(20);
    f.window->close();
    REQUIRE(wait_for([&] { return !f.window->isVisible(); }));
    CHECK_FALSE(f.preview().isVisible());  // it went with the main window ...
    f.window.reset();
    auto session = Session::load(f.session_file);
    CHECK(session->get_bool("preview.enabled", false));  // ... but is still on for the next start
    CHECK(session->get_int("preview.width", 0) == 640);
    CHECK(session->get_int("preview.height", 0) == 410);
}

TEST_CASE("a docked preview is restored docked and a floating one at its size", "[ui][qt][preview]") {
    Fixture f;
    write(f.dir / "a.txt");
    f.start();
    f.on();
    f.preview().set_docked(true);
    f.window.reset();
    f.start();
    REQUIRE(wait_for([&] { return f.preview().enabled(); }));
    CHECK(f.preview().docked());
    CHECK(f.window->outer_splitter()->indexOf(&f.pane()) == 1);
    CHECK_FALSE(f.preview().isVisible());
}

TEST_CASE("the preview is raised when the main window is activated and stays usable under a modal dialog", "[ui][qt][preview]") {
    Fixture f;
    write(f.dir / "a.txt");
    f.start();
    f.on();
    // a parentless window: a native transient parent would let a window-modal dialog on the main window block it
    CHECK(f.preview().windowHandle()->transientParent() == nullptr);
    auto* keep = ui::KeepAbove::of(&f.preview());
    REQUIRE(keep != nullptr);
    const int before = keep->raised();
    QEvent activate(QEvent::WindowActivate);
    QCoreApplication::sendEvent(f.window.get(), &activate);  // the window manager raised the main window over it
    CHECK(keep->raised() == before + 1);
    f.preview().set_docked(true);  // docked: no window to raise
    QCoreApplication::sendEvent(f.window.get(), &activate);
    CHECK(keep->raised() == before + 1);
    f.preview().set_docked(false);
    REQUIRE(wait_for([&] { return f.preview().isVisible(); }));
    QDialog* modal = ui::dialogs::error(f.window.get(), "Busy", "A dialog is open.");
    REQUIRE(wait_for([&] { return modal->isVisible(); }));
    // a click through the window system reaches the preview's dock button although the dialog blocks the main window
    QWidget* dock = f.pane().button(QStringLiteral("preview-dock"));
    QTest::mouseClick(f.preview().windowHandle(), Qt::LeftButton, Qt::NoModifier,
                      dock->mapTo(&f.preview(), dock->rect().center()));
    QCoreApplication::processEvents();
    CHECK(f.preview().docked());
    modal->close();
}

TEST_CASE("the preview window's place is the frame position and comes back unchanged", "[ui][qt][preview]") {
    Fixture f;
    write(f.dir / "a.txt");
    f.start();
    f.on();
    // first opening: placed next to the main window and saved as it is, though no move event follows the show
    f.window->save_session();
    auto session = Session::load(f.session_file);
    CHECK(session->get_int("preview.x", -1) == f.preview().pos().x());
    CHECK(session->get_int("preview.y", -1) == f.preview().pos().y());
    CHECK(f.preview().pos().y() != 0);  // 60 px below the main window's top
    f.preview().move(123, 97);
    f.preview().set_docked(true);  // a stay in the docked state keeps the floating place
    f.window->save_session();
    session = Session::load(f.session_file);
    CHECK(session->get_int("preview.x", -1) == 123);
    CHECK(session->get_int("preview.y", -1) == 97);
    f.preview().set_docked(false);
    f.window.reset();
    f.start();
    REQUIRE(wait_for([&] { return f.preview().isVisible(); }));
    CHECK(f.preview().pos() == QPoint(123, 97));  // frame to frame: no creeping
}

TEST_CASE("keys from the preview window run the window's commands, and none reaches the list under a dialog", "[ui][qt][preview]") {
    Fixture f;
    write(f.dir / "a.txt");
    write(f.dir / "b.txt");
    fs::create_directories(f.dir / "sub");
    f.start();
    f.select("a.txt");
    f.on();
    // F2 renames: the window's own handler, which a plain key event sent to the list would not run
    f.key(Qt::Key_F2, &f.preview());
    REQUIRE(wait_for([&] { return QApplication::activeModalWidget() != nullptr; }));
    auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
    REQUIRE(dialog != nullptr);
    dialog->reject();
    REQUIRE(wait_for([&] { return QApplication::activeModalWidget() == nullptr; }));
    // Delete asks before deleting
    f.key(Qt::Key_Delete, &f.preview());
    REQUIRE(wait_for([&] { return QApplication::activeModalWidget() != nullptr; }));
    // with that dialog open the unblocked preview window must not move the selection under it
    f.key(Qt::Key_Down, &f.preview());
    CHECK(f.tab()->selected_entries().size() == 1);
    CHECK(f.tab()->selected_entries()[0].name() == "a.txt");
    qobject_cast<QDialog*>(QApplication::activeModalWidget())->reject();
    REQUIRE(wait_for([&] { return QApplication::activeModalWidget() == nullptr; }));
    // Enter opens the selection (recorded, never launched)
    f.select("sub");
    f.key(Qt::Key_Return, &f.preview());
    REQUIRE(wait_for([&] { return f.tab()->current_dir() == f.dir / "sub"; }));
}

TEST_CASE("Ctrl+wheel zooms text by the same steps as the buttons", "[ui][qt][preview]") {
    Fixture f;
    write(f.dir / "a.txt", "some text");
    f.start();
    f.on();
    f.select("a.txt");
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Text; }));
    QWidget* v = f.window == nullptr ? nullptr : f.pane().findChild<QPlainTextEdit*>(QStringLiteral("preview-text"))->viewport();
    const auto wheel = [&](int delta) {
        QWheelEvent e(QPointF(10, 10), QPointF(v->mapToGlobal(QPoint(10, 10))), QPoint(), QPoint(0, delta), Qt::NoButton,
                      Qt::ControlModifier, Qt::NoScrollPhase, false);
        QCoreApplication::sendEvent(v, &e);
    };
    wheel(120);
    CHECK(f.pane().zoom() == 1.25);
    CHECK(f.pane().text_point_size() == Catch::Approx(pv::TEXT_POINTS * 1.25));
    f.pane().button(QStringLiteral("preview-zoom-in"))->click();  // continues from the wheel's zoom, no jump back
    CHECK(f.pane().zoom() == Catch::Approx(1.5625));
    CHECK(f.pane().text_point_size() == Catch::Approx(pv::TEXT_POINTS * 1.5625));
    for (int i = 0; i < 60; ++i) {
        wheel(-120);
    }
    CHECK(f.pane().zoom() == pv::MIN_ZOOM);
}

// Asked for 2026-12-02: the size text was read at stays for the next text file; Fit goes back to normal.
TEST_CASE("the text's zoom is kept for the next text file", "[ui][qt][preview]") {
    Fixture f;
    write(f.dir / "a.txt", "first");
    write(f.dir / "b.txt", "second");
    f.start();
    f.on();
    f.select("a.txt");
    REQUIRE(wait_for([&] { return f.pane().text() == QStringLiteral("first"); }));
    f.pane().button(QStringLiteral("preview-zoom-in"))->click();
    f.pane().button(QStringLiteral("preview-zoom-in"))->click();
    REQUIRE(f.pane().zoom() == Catch::Approx(1.5625));

    f.select("b.txt");
    REQUIRE(wait_for([&] { return f.pane().text() == QStringLiteral("second"); }));
    CHECK(f.pane().zoom() == Catch::Approx(1.5625));
    CHECK(f.pane().text_point_size() == Catch::Approx(pv::TEXT_POINTS * 1.5625));

    // a picture in between zooms on its own and leaves the text's size alone
    f.pane().show_image(QImage(8, 8, QImage::Format_RGB32));
    f.pane().set_zoom(4);
    f.select("a.txt");
    REQUIRE(wait_for([&] { return f.pane().text() == QStringLiteral("first"); }));
    CHECK(f.pane().zoom() == Catch::Approx(1.5625));

    f.pane().button(QStringLiteral("preview-fit"))->click();  // back to the normal size, also for the next one
    f.select("b.txt");
    REQUIRE(wait_for([&] { return f.pane().text() == QStringLiteral("second"); }));
    CHECK(f.pane().zoom() == 1);
}

// Asked for 2026-12-02: Markdown shows rendered by default; the button switches to the text and back.
// Asked for 2026-12-02: a Word document shows as rich text, with the button to its plain text; read-only.
TEST_CASE("a Word document shows as rich text, with its plain text a click away", "[ui][qt][preview][docx]") {
    Fixture f;
    const std::string ns = R"(xmlns:w="http://schemas.openxmlformats.org/wordprocessingml/2006/main")";
    const std::string document = "<w:document " + ns +
                                 "><w:body><w:p><w:pPr><w:pStyle w:val=\"Kop1\"/></w:pPr><w:r><w:t>Report</w:t></w:r>"
                                 "</w:p><w:p><w:r><w:rPr><w:b/></w:rPr><w:t>Bold</w:t></w:r><w:r><w:t> text</w:t>"
                                 "</w:r></w:p></w:body></w:document>";
    const std::string styles = "<w:styles " + ns +
                               "><w:style w:styleId=\"Kop1\"><w:name w:val=\"heading 1\"/></w:style></w:styles>";
    write_bytes(f.dir / "report.docx", fixtures::zip_store({{"word/document.xml", fixtures::text(document)},
                                                           {"word/styles.xml", fixtures::text(styles)}}));
    write_bytes(f.dir / "broken.docx", fixtures::text("not a zip"));
    f.start();
    f.on();
    f.select("report.docx");
    REQUIRE(wait_for([&] { return f.pane().shows_document(); }));
    CHECK(f.pane().content() == PreviewPane::Content::Markdown);  // the rich text view
    CHECK(f.pane().markdown_text().contains(QStringLiteral("Bold text")));
    CHECK(f.pane().markdown_view()->toHtml().contains(QStringLiteral("font-weight")));  // bold kept
    QToolButton* toggle = f.pane().button(QStringLiteral("preview-markdown"));
    REQUIRE(toggle->isVisibleTo(&f.pane()));
    toggle->click();
    CHECK(f.pane().content() == PreviewPane::Content::Text);
    CHECK(f.pane().text() == QStringLiteral("Report\nBold text\n"));
    QToolButton* edit = f.pane().button(QStringLiteral("preview-edit"));
    CHECK_FALSE(edit->isEnabled());  // never written back
    CHECK(edit->toolTip() == QStringLiteral("A Word document can't be edited here."));
    toggle->click();

    f.select("broken.docx");  // not a package: a message, no crash
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Message; }));
}

// Asked for 2026-12-08: a certificate file shows its details decoded, its PEM text a click away.
TEST_CASE("a certificate shows its details, with its text a click away", "[ui][qt][preview][x509]") {
    Fixture f;
    const fs::path data = fs::path(FILEEM_TEST_DATA) / "x509";
    std::filesystem::copy_file(data / "server.pem", f.dir / "server.crt");
    std::filesystem::copy_file(data / "ca-ec.der", f.dir / "ca.der");
    write(f.dir / "key.pem", "-----BEGIN PRIVATE KEY-----\nAAAA\n-----END PRIVATE KEY-----\n");
    f.start();
    f.on();
    f.select("server.crt");
    REQUIRE(wait_for([&] { return f.pane().shows_document(); }));
    CHECK(f.pane().content() == PreviewPane::Content::Markdown);
    const QString details = f.pane().markdown_text();
    CHECK(details.contains(QStringLiteral("test.example")));
    CHECK(details.contains(QStringLiteral("1A:2B:3C")));
    CHECK(details.contains(QStringLiteral("2036-12-05 09:58:28 UTC")));
    QToolButton* toggle = f.pane().button(QStringLiteral("preview-markdown"));
    REQUIRE(toggle->isVisibleTo(&f.pane()));
    toggle->click();
    CHECK(f.pane().content() == PreviewPane::Content::Text);
    CHECK(f.pane().text().startsWith(QStringLiteral("-----BEGIN CERTIFICATE-----")));  // the file itself
    CHECK(toggle->toolTip() == QStringLiteral("Show the certificate's details"));
    CHECK(f.pane().button(QStringLiteral("preview-edit"))->toolTip() ==
          QStringLiteral("A certificate is shown decoded; it can't be edited here."));
    toggle->click();

    // DER: binary, so its text is the details too
    f.select("ca.der");
    REQUIRE(wait_for([&] { return f.pane().shows_document() && f.pane().markdown_text().contains(QStringLiteral("Test CA")); }));
    toggle->click();
    CHECK(f.pane().text().startsWith(QStringLiteral("Certificate\n  Common name            Test CA\n")));
    toggle->click();

    // a .pem without a certificate is just text, editable as before
    f.select("key.pem");
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Text && f.pane().text().contains(QStringLiteral("PRIVATE KEY")); }));
    CHECK_FALSE(f.pane().shows_document());
    CHECK(f.pane().button(QStringLiteral("preview-edit"))->isEnabled());
}

// Asked for 2026-12-08: an archive shows its folders and files; one that can't be read says why. Since 2026-12-11 as
// a tree to walk through (its text form is still the pane's text).
TEST_CASE("an archive shows the folders and files in it", "[ui][qt][preview][listing]") {
    Fixture f;
    write_bytes(f.dir / "pack.zip", fixtures::zip_store({{"docs/readme.txt", fixtures::text("hello")},
                                                        {"top.txt", fixtures::text("top")}}));
    write_bytes(f.dir / "junk.7z", fixtures::text("not an archive"));
    f.start();
    f.on();
    f.select("pack.zip");
    REQUIRE(wait_for([&] { return f.pane().text().startsWith(QStringLiteral("ZIP archive")); }));
    CHECK(f.pane().content() == PreviewPane::Content::Archive);
    const QString text = f.pane().text();
    CHECK(text.startsWith(QStringLiteral("ZIP archive · 2 files, 1 folder · 8 bytes\n\ndocs/\n  readme.txt  5 bytes")));
    CHECK(text.contains(QStringLiteral("\ntop.txt       3 bytes")));
    ui::ArchiveView* view = f.pane().archive_view();
    REQUIRE(view->isVisibleTo(&f.pane()));
    QTreeWidget* tree = view->tree_widget();
    REQUIRE(tree->topLevelItemCount() == 2);
    CHECK(tree->topLevelItem(0)->text(0) == QStringLiteral("docs"));
    CHECK(tree->topLevelItem(0)->child(0)->text(0) == QStringLiteral("readme.txt"));
    CHECK(tree->topLevelItem(0)->child(0)->text(1) == QStringLiteral("5 bytes"));
    CHECK(tree->topLevelItem(1)->text(0) == QStringLiteral("top.txt"));
    CHECK(view->findChild<QLabel*>(QStringLiteral("archive-summary"))->text() ==
          QStringLiteral("ZIP archive · 2 files, 1 folder · 8 bytes"));
    CHECK_FALSE(f.pane().button(QStringLiteral("preview-format"))->isVisibleTo(&f.pane()));

    f.select("junk.7z");
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Message; }));
    CHECK(view->tree_widget()->topLevelItemCount() == 0);  // the tree went with it
}

namespace {

fixtures::Bytes png(int w, int h) {
    QImage image(w, h, QImage::Format_RGB32);
    image.fill(Qt::red);
    QByteArray bytes;
    QBuffer buffer(&bytes);
    buffer.open(QIODevice::WriteOnly);
    image.save(&buffer, "PNG");
    return fixtures::Bytes(bytes.begin(), bytes.end());
}

std::string read_text(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), {});
}

/// A plain tar archive (ustar) holding one file.
fixtures::Bytes ustar(const std::string& name, const std::string& content) {
    fixtures::Bytes out(512, 0);
    const auto put = [&out](std::size_t at, const std::string& v) { std::copy(v.begin(), v.end(), out.begin() + at); };
    char octal[16];
    put(0, name);
    put(100, "0000644");
    put(108, "0000000");
    put(116, "0000000");
    std::snprintf(octal, sizeof octal, "%011o", static_cast<unsigned>(content.size()));
    put(124, octal);
    put(136, "14000000000");
    out[156] = '0';
    put(257, "ustar");
    put(263, "00");
    std::fill(out.begin() + 148, out.begin() + 156, ' ');
    unsigned sum = 0;
    for (const auto b : out) {
        sum += b;
    }
    std::snprintf(octal, sizeof octal, "%06o", sum);
    put(148, octal);
    out[154] = 0;
    fixtures::Bytes data(content.begin(), content.end());
    data.resize((content.size() + 511) / 512 * 512, 0);
    out.insert(out.end(), data.begin(), data.end());
    out.resize(out.size() + 1024, 0);
    return out;
}

QAction* menu_action(QMenu& menu, const char* id) {
    for (QAction* a : menu.actions()) {
        if (a->objectName() == QLatin1String(id)) {
            return a;
        }
    }
    return nullptr;
}

}  // namespace

// Asked for 2026-12-11: walk through an archive, preview a file in it, extract files and folders from it.
TEST_CASE("a file selected in an archive's tree is previewed below it", "[ui][qt][preview][listing]") {
    Fixture f;
    fixtures::Bytes binary{0, 1, 2, 0, 0, 3};
    write_bytes(f.dir / "pack.zip", fixtures::zip_store({{"docs/readme.txt", fixtures::text("hello")},
                                                        {"pic/dot.png", png(3, 2)},
                                                        {"data.bin", binary}}));
    f.start();
    f.on();
    f.select("pack.zip");
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Archive; }));
    ui::ArchiveView* view = f.pane().archive_view();
    CHECK(view->entry_message() == QStringLiteral("Select a file to preview it."));

    REQUIRE(view->select_path("docs/readme.txt"));
    REQUIRE(wait_for([&] { return view->entry_text() == QStringLiteral("hello"); }));
    CHECK_FALSE(f.preview().loading_entry());

    REQUIRE(view->select_path("pic/dot.png"));
    REQUIRE(wait_for([&] { return view->shows_entry_image(); }));
    CHECK(view->entry_image_size() == QSize(3, 2));

    REQUIRE(view->select_path("data.bin"));
    REQUIRE(wait_for([&] { return view->entry_message().contains(QStringLiteral("no preview")); }));
    CHECK(view->entry_message().startsWith(QStringLiteral("data.bin\n6 bytes")));

    REQUIRE(view->select_path("docs"));  // a folder: its name and how much is in it
    REQUIRE(wait_for([&] { return view->entry_message() == QStringLiteral("docs\nFolder · 1 item"); }));

    // files picked quickly one after another: the last one shows, never a read that comes back later
    REQUIRE(view->select_path("docs/readme.txt"));
    REQUIRE(wait_for([&] { return view->entry_text() == QStringLiteral("hello"); }));
    REQUIRE(view->select_path("pic/dot.png"));
    REQUIRE(view->select_path("data.bin"));
    REQUIRE(wait_for([&] { return !f.preview().loading_entry(); }));
    CHECK(view->entry_message().contains(QStringLiteral("no preview")));
    CHECK_FALSE(view->shows_entry_image());
}

TEST_CASE("the archive tree's menu extracts the selected files and folders", "[ui][qt][preview][listing][chosen]") {
    Fixture f;
    write_bytes(f.dir / "pack.zip", fixtures::zip_store({{"proj/docs/readme.txt", fixtures::text("hello")},
                                                        {"proj/top.txt", fixtures::text("top")}}));
    write_bytes(f.dir / "pack.tar", ustar("a.txt", "abc"));
    f.start();
    f.on();
    f.select("pack.zip");
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Archive; }));
    ui::ArchiveView* view = f.pane().archive_view();

    // Extract here: next to the archive, as itself, and selected in the list
    REQUIRE(view->select_path("proj/docs/readme.txt"));
    {
        const auto menu = view->make_menu();
        QAction* here = menu_action(*menu, "archive-extract-here");
        REQUIRE(here != nullptr);
        REQUIRE(here->isEnabled());
        here->trigger();
    }
    REQUIRE(wait_for([&] { return fs::exists(f.dir / "readme.txt"); }));
    CHECK(read_text(f.dir / "readme.txt") == "hello");
    CHECK_FALSE(fs::exists(f.dir / "proj"));
    REQUIRE(wait_for([&] { return f.window->operations().running_count() == 0; }));

    // Extract to…: a folder named in the dialog, made when it isn't there yet
    REQUIRE(view->select_path("proj/docs"));
    QDialog* dialog = nullptr;
    {
        const auto menu = view->make_menu();
        menu_action(*menu, "archive-extract-to")->trigger();
    }
    for (QWidget* w : QApplication::topLevelWidgets()) {
        if (auto* d = qobject_cast<QDialog*>(w); d != nullptr && d->isVisible()) {
            dialog = d;
        }
    }
    REQUIRE(dialog != nullptr);
    // on the window the pane is in (the preview's own here; the main window while docked)
    REQUIRE(dialog->parentWidget() != nullptr);
    CHECK(dialog->parentWidget()->window() == f.pane().window());
    auto* editor = dialog->findChild<QLineEdit*>(QStringLiteral("dialog-editor"));
    REQUIRE(editor != nullptr);
    CHECK(editor->text().toStdString() == f.dir.string());  // starts at the archive's folder
    editor->setText(QString::fromStdString((f.dir / "out" / "here").string()));
    dialog->findChild<QPushButton*>(QStringLiteral("dialog-ok"))->click();
    REQUIRE(wait_for([&] { return fs::exists(f.dir / "out" / "here" / "docs" / "readme.txt"); }));
    CHECK(read_text(f.dir / "out" / "here" / "docs" / "readme.txt") == "hello");
    CHECK_FALSE(fs::exists(f.dir / "out" / "here" / "top.txt"));
    REQUIRE(wait_for([&] { return f.window->operations().running_count() == 0; }));

    // a tar archive is listed, but Extract doesn't take tar: the commands say so
    // (the list reloads after an extraction, which may drop a selection made meanwhile: select until it sticks)
    f.wait_idle();
    REQUIRE(wait_for([&] {
        f.select("pack.tar");
        return f.pane().text().startsWith(QStringLiteral("tar archive"));
    }));
    INFO(f.pane().text().toStdString());
    REQUIRE(view->select_path("a.txt"));
    REQUIRE(wait_for([&] { return view->entry_text() == QStringLiteral("abc"); }));  // previewed all the same
    const auto menu = view->make_menu();
    QAction* here = menu_action(*menu, "archive-extract-here");
    CHECK_FALSE(here->isEnabled());
    CHECK(here->toolTip() == QStringLiteral("Only ZIP, 7z and RAR archives can be extracted"));
    CHECK_FALSE(menu_action(*menu, "archive-extract-to")->isEnabled());

    // docked, the folder is asked for on the main window (the preview's own window is hidden then)
    f.preview().set_docked(true);
    REQUIRE(wait_for([&] {
        f.select("pack.zip");
        return f.pane().text().startsWith(QStringLiteral("ZIP archive"));
    }));
    REQUIRE(view->select_path("proj/top.txt"));
    {
        const auto again = view->make_menu();
        menu_action(*again, "archive-extract-to")->trigger();
    }
    QDialog* docked_dialog = nullptr;
    for (QWidget* w : QApplication::topLevelWidgets()) {
        if (auto* d = qobject_cast<QDialog*>(w); d != nullptr && d->isVisible()) {
            docked_dialog = d;
        }
    }
    REQUIRE(docked_dialog != nullptr);
    REQUIRE(docked_dialog->parentWidget() != nullptr);
    CHECK(docked_dialog->parentWidget()->window() == f.window.get());
    docked_dialog->findChild<QPushButton*>(QStringLiteral("dialog-cancel"))->click();
}

// Asked for 2026-12-08: PowerPoint and Excel files show as rich text too, read-only.
TEST_CASE("a presentation and a workbook show as rich text", "[ui][qt][preview][docx]") {
    Fixture f;
    const std::string p = R"(xmlns:p="p" xmlns:a="a" xmlns:r="r")";
    write_bytes(f.dir / "talk.pptx",
                fixtures::zip_store({{"ppt/presentation.xml",
                                      fixtures::text("<p:presentation " + p +
                                                     R"(><p:sldIdLst><p:sldId id="256" r:id="rId1"/></p:sldIdLst></p:presentation>)")},
                                     {"ppt/_rels/presentation.xml.rels",
                                      fixtures::text(R"(<Relationships><Relationship Id="rId1" Target="slides/slide1.xml"/></Relationships>)")},
                                     {"ppt/slides/slide1.xml",
                                      fixtures::text("<p:sld " + p + "><p:sp><p:txBody><a:p><a:r><a:t>Hello slides</a:t>"
                                                                     "</a:r></a:p></p:txBody></p:sp></p:sld>")}}));
    write_bytes(f.dir / "costs.xlsx",
                fixtures::zip_store({{"xl/workbook.xml",
                                      fixtures::text(R"(<workbook><sheets><sheet name="Costs" r:id="a"/></sheets></workbook>)")},
                                     {"xl/_rels/workbook.xml.rels",
                                      fixtures::text(R"(<Relationships><Relationship Id="a" Target="worksheets/sheet1.xml"/></Relationships>)")},
                                     {"xl/worksheets/sheet1.xml",
                                      fixtures::text(R"(<worksheet><sheetData><row r="1"><c r="A1" t="inlineStr"><is><t>Tea</t></is></c>)"
                                                     R"(<c r="B1"><v>3</v></c></row></sheetData></worksheet>)")}}));
    f.start();
    f.on();
    f.select("talk.pptx");
    REQUIRE(wait_for([&] { return f.pane().shows_document(); }));
    CHECK(f.pane().markdown_text().contains(QStringLiteral("Hello slides")));
    QToolButton* edit = f.pane().button(QStringLiteral("preview-edit"));
    f.pane().button(QStringLiteral("preview-markdown"))->click();
    CHECK(f.pane().text() == QStringLiteral("Slide 1\nHello slides\n"));  // the plain text
    CHECK(edit->toolTip() == QStringLiteral("A PowerPoint presentation can't be edited here."));
    f.pane().button(QStringLiteral("preview-markdown"))->click();
    f.select("costs.xlsx");
    REQUIRE(wait_for([&] { return f.pane().shows_document() && f.pane().markdown_text().startsWith(QStringLiteral("Costs")); }));
    CHECK(f.pane().markdown_text().contains(QStringLiteral("Tea")));
    f.pane().button(QStringLiteral("preview-markdown"))->click();
    CHECK(f.pane().text() == QStringLiteral("Costs\nTea\t3\n"));
    f.pane().button(QStringLiteral("preview-markdown"))->click();
}

// Asked for 2026-12-22: Pages and Numbers files (iwork_test.cpp has the formats themselves).
TEST_CASE("Pages and Numbers documents show their text, their pages or their picture", "[ui][qt][preview][iwork]") {
    Fixture f;
    const std::string sf = R"(xmlns:sf="sf" xmlns:sl="sl" xmlns:ls="ls")";
    write_bytes(f.dir / "letter.pages",
                fixtures::zip_store({{"index.xml", fixtures::text("<sl:document " + sf +
                                                                  "><sf:text-storage sf:kind=\"body\"><sf:text-body><sf:p>Dear reader"
                                                                  "</sf:p></sf:text-body></sf:text-storage></sl:document>")}}));
    write_bytes(f.dir / "laid-out.pages", fixtures::zip_store({{"QuickLook/Preview.pdf", fixtures::pdf(2, "Pages")}}));
    write_bytes(f.dir / "picture.pages", fixtures::zip_store({{"preview.jpg", fixtures::png(8, 6, 200, 10, 10)}}));
    write_bytes(f.dir / "costs.numbers",
                fixtures::zip_store({{"index.xml",
                                      fixtures::text("<ls:document " + sf +
                                                     "><ls:workspace ls:workspace-name=\"Costs\"><sf:tabular-model sf:name=\"Food\">"
                                                     "<sf:datasource><sf:t sf:ct=\"0\"><sf:ct sfa:s=\"Tea\"/></sf:t><sf:n sf:v=\"3\"/>"
                                                     "</sf:datasource></sf:tabular-model></ls:workspace></ls:document>")}}));
    write_bytes(f.dir / "secret.numbers", fixtures::zip_store({{".iwph", fixtures::text("x")}}));
    write_bytes(f.dir / "broken.pages", fixtures::text("not a zip"));
    f.start();
    f.on();

    f.select("letter.pages");
    REQUIRE(wait_for([&] { return f.pane().shows_document(); }));
    CHECK(f.pane().markdown_text().contains(QStringLiteral("Dear reader")));
    CHECK(f.pane().button(QStringLiteral("preview-edit"))->toolTip() == QStringLiteral("A Pages document can't be edited here."));

    f.select("costs.numbers");
    REQUIRE(wait_for([&] { return f.pane().shows_document() && f.pane().markdown_text().startsWith(QStringLiteral("Costs")); }));
    CHECK(f.pane().button(QStringLiteral("preview-edit"))->toolTip() ==
          QStringLiteral("A Numbers spreadsheet can't be edited here."));
    f.pane().button(QStringLiteral("preview-markdown"))->click();
    CHECK(f.pane().text() == QStringLiteral("Costs\nFood\nTea\t3\n"));
    f.pane().button(QStringLiteral("preview-markdown"))->click();

    f.select("laid-out.pages");
    REQUIRE(wait_for([&] { return f.pane().pdf_pages() == 2; }));

    f.select("picture.pages");
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Image; }));

    f.select("secret.numbers");
    REQUIRE(wait_for([&] { return f.pane().message().contains(QStringLiteral("protected with a password")); }));

    f.select("broken.pages");
    REQUIRE(wait_for([&] { return f.pane().message().contains(QStringLiteral("not an iWork document")); }));
}

TEST_CASE("a Markdown file shows rendered, with a button to its text that is kept for the next one",
          "[ui][qt][preview]") {
    Fixture f;
    write(f.dir / "a.md", "# Title\n\nSome **bold** text and a [link](https://example.com).\n\n- one\n- two\n");
    write(f.dir / "b.markdown", "## Second\n");
    write(f.dir / "c.txt", "# not markdown\n");
    write_bytes(f.dir / "pic.png", fixtures::png(8, 8, 200, 10, 10));
    f.start();
    f.on();

    f.select("a.md");
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Markdown; }));
    QToolButton* toggle = f.pane().button(QStringLiteral("preview-markdown"));
    REQUIRE(toggle != nullptr);
    CHECK(toggle->isVisibleTo(&f.pane()));
    CHECK(toggle->isChecked());
    CHECK(toggle->toolTip() == QStringLiteral("Show as text"));
    const QString shown = f.pane().markdown_text();
    CHECK(shown.contains(QStringLiteral("Title")));
    CHECK_FALSE(shown.contains(QStringLiteral("# Title")));  // rendered: no marks
    CHECK_FALSE(shown.contains(QStringLiteral("**")));
    CHECK(f.pane().text().startsWith(QStringLiteral("# Title")));  // the file's text is still there
    // the text's tools are for the text
    CHECK_FALSE(f.pane().button(QStringLiteral("preview-wrap"))->isVisibleTo(&f.pane()));
    CHECK_FALSE(f.pane().button(QStringLiteral("preview-find"))->isVisibleTo(&f.pane()));
    // nothing is followed or loaded from the file's references
    QTextBrowser* view = f.pane().markdown_view();
    CHECK_FALSE(view->openLinks());
    CHECK_FALSE(view->openExternalLinks());
    // nothing is loaded: an empty picture, not the file's 8 x 8 one. Never a null answer (this test wanted one until
    // 2026-12-22): QTextDocument then opens the file itself
    const QVariant picture = view->loadResource(
        QTextDocument::ImageResource, QUrl::fromLocalFile(QString::fromStdString(fs_util::to_utf8(f.dir / "pic.png"))));
    REQUIRE_FALSE(picture.isNull());
    CHECK(picture.value<QImage>().size() == QSize(1, 1));

    // the zoom works on the rendered text and is the text's zoom
    f.pane().button(QStringLiteral("preview-zoom-in"))->click();
    CHECK(view->document()->defaultFont().pointSizeF() == Catch::Approx(pv::TEXT_POINTS * pv::ZOOM_STEP));

    toggle->click();  // to the text
    CHECK(f.pane().content() == PreviewPane::Content::Text);
    CHECK_FALSE(toggle->isChecked());
    CHECK(toggle->toolTip() == QStringLiteral("Show rendered"));
    CHECK(f.pane().button(QStringLiteral("preview-wrap"))->isVisibleTo(&f.pane()));
    CHECK(f.pane().text_point_size() == Catch::Approx(pv::TEXT_POINTS * pv::ZOOM_STEP));

    f.select("b.markdown");  // the choice is kept
    REQUIRE(wait_for([&] { return f.pane().text().startsWith(QStringLiteral("## Second")); }));
    CHECK(f.pane().content() == PreviewPane::Content::Text);
    CHECK(f.pane().shows_markdown());
    toggle->click();  // back to rendered
    CHECK(f.pane().content() == PreviewPane::Content::Markdown);
    CHECK(f.pane().markdown_text().trimmed() == QStringLiteral("Second"));

    f.select("c.txt");  // plain text: no button, never rendered
    REQUIRE(wait_for([&] { return f.pane().text().startsWith(QStringLiteral("# not")); }));
    CHECK(f.pane().content() == PreviewPane::Content::Text);
    CHECK_FALSE(toggle->isVisibleTo(&f.pane()));
    CHECK_FALSE(f.pane().shows_markdown());

    f.select("a.md");
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Markdown; }));
}

namespace {

/// The open modal dialog's button ("dialog-ok", "dialog-cancel"), clicked; false when there is no such dialog.
bool answer_dialog(const char* button) {
    if (!wait_for([] { return QApplication::activeModalWidget() != nullptr; })) {
        return false;
    }
    auto* b = QApplication::activeModalWidget()->findChild<QPushButton*>(QString::fromLatin1(button));
    if (b == nullptr) {
        return false;
    }
    b->click();
    return wait_for([] { return QApplication::activeModalWidget() == nullptr; });
}

std::string read_all(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

}  // namespace

// Asked for 2026-12-02: the line filter shows only matching lines, wildcards, never a regex.
TEST_CASE("the text's line filter shows only the lines that match, with wildcards", "[ui][qt][preview][lines]") {
    Fixture f;
    write(f.dir / "a.txt", "alpha one\nbeta two\nalpha three\ngamma (x)\n");
    write(f.dir / "b.txt", "nothing\nalpha again\n");
    f.start();
    f.on();
    f.select("a.txt");
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Text; }));
    QToolButton* button = f.pane().button(QStringLiteral("preview-line-filter"));
    REQUIRE(button->isVisibleTo(&f.pane()));
    button->click();
    CHECK(f.pane().line_filter_open());
    QTest::keyClicks(f.pane().line_filter_field(), QStringLiteral("ALPHA"));
    CHECK(f.pane().text() == QStringLiteral("alpha one\nalpha three"));
    CHECK(f.pane().line_filter_count() == QStringLiteral("2 of 4 lines"));
    f.pane().set_line_filter(QStringLiteral("a*t"));
    CHECK(f.pane().text() == QStringLiteral("beta two\nalpha three"));
    f.pane().set_line_filter(QStringLiteral("(x)"));  // not a regex group
    CHECK(f.pane().text() == QStringLiteral("gamma (x)"));  // no empty line after the last one shown
    CHECK(f.pane().button(QStringLiteral("preview-edit"))->isEnabled());  // filtered lines can be edited too

    // another file is shown whole: the filter goes (asked for 2026-12-02)
    f.pane().set_line_filter(QStringLiteral("alpha"));
    f.select("b.txt");
    REQUIRE(wait_for([&] { return f.pane().text() == QStringLiteral("nothing\nalpha again\n"); }));
    CHECK_FALSE(f.pane().line_filter_open());
    CHECK_FALSE(f.pane().line_filtered());
    CHECK(f.pane().line_filter_field()->text().isEmpty());
    CHECK_FALSE(button->isChecked());
    button->click();
    f.pane().set_line_filter(QStringLiteral("alpha"));
    CHECK(f.pane().line_filter_count() == QStringLiteral("1 of 2 lines"));

    // Escape in the field closes the bar and every line shows again
    QTest::keyClick(f.pane().line_filter_field(), Qt::Key_Escape);
    CHECK_FALSE(f.pane().line_filter_open());
    CHECK(f.pane().text() == QStringLiteral("nothing\nalpha again\n"));
    CHECK_FALSE(button->isChecked());
}

// Asked for 2026-12-02: log files show errors red, warnings yellow, debug green, switchable.
// Asked for 2026-12-02: programming languages and formats are coloured; the colours button (shared with
// log files) switches them, on by default.
TEST_CASE("code and formats are coloured by syntax, switched with the colours button", "[ui][qt][preview][syntax]") {
    Fixture f;
    write(f.dir / "a.json", "{\n  \"name\": \"fileEm\",\n  \"n\": 3\n}\n");
    write(f.dir / "b.py", "\"\"\"doc\nmore\"\"\"\ndef f(): return None\n");
    write(f.dir / "notes.txt", "def plain\n");
    f.start();
    f.on();
    f.select("a.json");
    REQUIRE(wait_for([&] { return f.pane().text().startsWith(QStringLiteral("{")); }));
    QToolButton* toggle = f.pane().button(QStringLiteral("preview-colours"));
    REQUIRE(toggle->isVisibleTo(&f.pane()));
    CHECK(toggle->isChecked());
    CHECK(toggle->toolTip() == QStringLiteral("JSON colours: on"));
    CHECK(f.pane().colour_at(1, 2) == ui::mdi::color("syntax-key"));       // "name"
    CHECK(f.pane().colour_at(1, 10) == ui::mdi::color("syntax-string"));   // "fileEm"
    CHECK(f.pane().colour_at(2, 7) == ui::mdi::color("syntax-number"));    // 3
    CHECK_FALSE(f.pane().colour_at(0, 0).isValid());                      // { is plain

    f.select("b.py");  // a string over two lines, then a keyword
    REQUIRE(wait_for([&] { return f.pane().text().startsWith(QStringLiteral("\"\"\"doc")); }));
    CHECK(f.pane().colour_at(1, 0) == ui::mdi::color("syntax-string"));
    CHECK(f.pane().colour_at(2, 0) == ui::mdi::color("syntax-keyword"));
    CHECK(f.pane().colour_at(2, 18) == ui::mdi::color("syntax-literal"));

    // typing while editing colours as it goes
    f.pane().start_edit();
    auto* text = f.pane().findChild<QPlainTextEdit*>(QStringLiteral("preview-text"));
    QTextCursor c(text->document()->findBlockByNumber(2));
    c.insertText(QStringLiteral("# note\n"));
    CHECK(f.pane().colour_at(2, 0) == ui::mdi::color("syntax-comment"));
    f.pane().discard_edit();

    toggle->click();  // off, and kept for the next file
    CHECK_FALSE(f.pane().colours());
    CHECK_FALSE(f.pane().colour_at(2, 0).isValid());
    CHECK(toggle->toolTip() == QStringLiteral("Python colours: off"));
    f.select("a.json");
    REQUIRE(wait_for([&] { return f.pane().text().startsWith(QStringLiteral("{")); }));
    CHECK_FALSE(f.pane().colour_at(1, 2).isValid());
    toggle->click();
    CHECK(f.pane().colour_at(1, 2) == ui::mdi::color("syntax-key"));

    f.select("notes.txt");  // no language: nothing coloured, no button
    REQUIRE(wait_for([&] { return f.pane().text().startsWith(QStringLiteral("def plain")); }));
    CHECK_FALSE(f.pane().colour_at(0, 0).isValid());
    CHECK_FALSE(toggle->isVisibleTo(&f.pane()));
}

TEST_CASE("a log file's lines are coloured by level, and the colours switch off and stay off", "[ui][qt][preview][lines]") {
    Fixture f;
    write(f.dir / "app.log", "INFO start\nERROR broke\nWARN low\nDEBUG detail\n");
    write(f.dir / "b.log", "ERROR again\n");
    write(f.dir / "notes.txt", "ERROR in a note\n");
    f.start();
    f.on();
    f.select("app.log");
    REQUIRE(wait_for([&] { return f.pane().text().startsWith(QStringLiteral("INFO")); }));
    QToolButton* toggle = f.pane().button(QStringLiteral("preview-colours"));
    REQUIRE(toggle->isVisibleTo(&f.pane()));
    CHECK(toggle->isChecked());
    CHECK_FALSE(f.pane().line_colour(0).isValid());
    CHECK(f.pane().line_colour(1) == ui::mdi::color("log-error"));
    CHECK(f.pane().line_colour(2) == ui::mdi::color("log-warning"));
    CHECK(f.pane().line_colour(3) == ui::mdi::color("log-debug"));
    CHECK(f.pane().line_colour(1).red() > f.pane().line_colour(1).green());    // red
    CHECK(f.pane().line_colour(3).green() > f.pane().line_colour(3).red());    // green

    toggle->click();
    CHECK_FALSE(f.pane().colours());
    CHECK_FALSE(f.pane().line_colour(1).isValid());
    f.select("b.log");  // kept for the next log
    REQUIRE(wait_for([&] { return f.pane().text().startsWith(QStringLiteral("ERROR again")); }));
    CHECK_FALSE(f.pane().line_colour(0).isValid());
    toggle->click();
    CHECK(f.pane().line_colour(0) == ui::mdi::color("log-error"));

    f.select("notes.txt");  // not a log: no colours, no switch
    REQUIRE(wait_for([&] { return f.pane().text().startsWith(QStringLiteral("ERROR in")); }));
    CHECK_FALSE(f.pane().line_colour(0).isValid());
    CHECK_FALSE(toggle->isVisibleTo(&f.pane()));
}

// Asked for 2026-12-02: a quick edit of a text file, saved in its own encoding and line ends.
TEST_CASE("a text file can be edited in the preview and saved in one step, keeping its line ends",
          "[ui][qt][preview][edit]") {
    Fixture f;
    write(f.dir / "a.txt", "one\r\ntwo\r\n");
    write(f.dir / "other.txt", "other");
    f.start();
    f.on();
    f.select("a.txt");
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Text; }));
    QToolButton* edit = f.pane().button(QStringLiteral("preview-edit"));
    QToolButton* save = f.pane().button(QStringLiteral("preview-text-save"));
    REQUIRE(edit->isVisibleTo(&f.pane()));
    REQUIRE(edit->isEnabled());
    CHECK_FALSE(save->isVisibleTo(&f.pane()));
    edit->click();
    REQUIRE(f.pane().editing());
    auto* text = f.pane().findChild<QPlainTextEdit*>(QStringLiteral("preview-text"));
    CHECK_FALSE(text->isReadOnly());
    CHECK_FALSE(save->isEnabled());  // nothing changed yet
    QTextCursor c = text->textCursor();
    c.movePosition(QTextCursor::End);
    text->setTextCursor(c);
    QTest::keyClicks(text, QStringLiteral("three"));
    CHECK(f.pane().has_unsaved_edits());
    CHECK(save->isEnabled());

    // the selection moves on: asked whether to drop the changes (once); Cancel keeps the edited file shown
    f.select("other.txt");
    REQUIRE(answer_dialog("dialog-cancel"));
    QTest::qWait(pv::SETTLE_MS * 3);
    CHECK(QApplication::activeModalWidget() == nullptr);  // not asked again for the same move
    CHECK(f.pane().editing());
    CHECK(f.pane().text().endsWith(QStringLiteral("three")));

    // Ctrl+S saves: the file keeps its \r\n, editing ends, and the preview follows the selection again
    QTest::keyClick(text, Qt::Key_S, Qt::ControlModifier);
    REQUIRE(wait_for([&] { return !f.pane().editing(); }));
    CHECK(read_all(f.dir / "a.txt") == "one\r\ntwo\r\nthree");
    REQUIRE(wait_for([&] { return f.pane().text() == QStringLiteral("other"); }));
    for (const auto& entry : fs::directory_iterator(f.dir)) {
        CHECK(entry.path().filename().string().find(".part") == std::string::npos);  // no temp file left
    }
}

// Asked for 2026-12-02: moving off an edited file asks; Discard shows what is selected now.
TEST_CASE("moving the selection off an edited file asks, and Discard follows the selection", "[ui][qt][preview][edit]") {
    Fixture f;
    write(f.dir / "a.txt", "mine\n");
    write(f.dir / "other.txt", "other");
    f.start();
    f.on();
    f.select("a.txt");
    REQUIRE(wait_for([&] { return f.pane().text() == QStringLiteral("mine\n"); }));
    f.pane().start_edit();
    auto* text = f.pane().findChild<QPlainTextEdit*>(QStringLiteral("preview-text"));
    QTest::keyClicks(text, QStringLiteral("x"));
    f.select("other.txt");
    REQUIRE(answer_dialog("dialog-ok"));
    REQUIRE(wait_for([&] { return f.pane().text() == QStringLiteral("other"); }));
    CHECK_FALSE(f.pane().editing());
    CHECK(read_all(f.dir / "a.txt") == "mine\n");
}

// Asked for 2026-12-02: editing while the line filter shows some lines; the save writes the whole file,
// the hidden lines as they were.
TEST_CASE("an edit made while lines are filtered saves the whole file", "[ui][qt][preview][edit][lines]") {
    Fixture f;
    write(f.dir / "a.log", "INFO start\r\nERROR one\r\nINFO middle\r\nERROR two\r\nINFO end\r\n");
    f.start();
    f.on();
    f.select("a.log");
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Text; }));
    f.pane().set_line_filter_open(true);
    f.pane().set_line_filter(QStringLiteral("error"));
    REQUIRE(f.pane().text() == QStringLiteral("ERROR one\nERROR two"));
    QToolButton* edit = f.pane().button(QStringLiteral("preview-edit"));
    REQUIRE(edit->isEnabled());
    edit->click();
    REQUIRE(f.pane().editing());
    auto* text = f.pane().findChild<QPlainTextEdit*>(QStringLiteral("preview-text"));
    const auto replace_all = [&](const QString& with) {  // as typing does (setPlainText clears "modified")
        QTextCursor c(text->document());
        c.select(QTextCursor::Document);
        c.insertText(with);
    };
    replace_all(QStringLiteral("ERROR one fixed\nERROR two"));
    CHECK(f.pane().has_unsaved_edits());
    CHECK(f.pane().edited_text() == QStringLiteral("INFO start\nERROR one fixed\nINFO middle\nERROR two\nINFO end\n"));

    // another filter while editing keeps the edit: it is made from the edited whole text
    f.pane().set_line_filter(QStringLiteral("middle"));
    CHECK(f.pane().text() == QStringLiteral("INFO middle"));
    CHECK(f.pane().has_unsaved_edits());
    replace_all(QStringLiteral("INFO middle!"));
    f.pane().set_line_filter(QString());  // every line again
    CHECK(f.pane().text() == QStringLiteral("INFO start\nERROR one fixed\nINFO middle!\nERROR two\nINFO end\n"));
    f.pane().set_line_filter(QStringLiteral("error"));

    QTest::keyClick(text, Qt::Key_S, Qt::ControlModifier);
    REQUIRE(wait_for([&] { return !f.pane().editing(); }));
    // the whole file, its \r\n kept, whatever the filter showed
    CHECK(read_all(f.dir / "a.log") == "INFO start\r\nERROR one fixed\r\nINFO middle!\r\nERROR two\r\nINFO end\r\n");
    CHECK(f.pane().text() == QStringLiteral("ERROR one fixed\nERROR two"));  // still filtered
}

// Asked for 2026-12-07: the text being edited has a red border (the theme's danger colour), not the blue
// focus border.
TEST_CASE("the text being edited has a red border", "[ui][qt][preview][edit]") {
    Fixture f;
    write(f.dir / "a.txt", "one\ntwo\n");
    f.start();
    f.on();
    f.select("a.txt");
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Text; }));
    auto* text = f.pane().findChild<QPlainTextEdit*>(QStringLiteral("preview-text"));
    REQUIRE(text != nullptr);
    const auto border = [&] {
        QCoreApplication::processEvents();
        const QImage image = text->grab().toImage();
        return image.pixelColor(0, image.height() / 2).rgb();
    };
    // Classic (no theme sheet): app.qss's red; a theme: its own @danger, in light and dark
    struct Look {
        theme::Family family;
        bool dark;
        QColor red;
    };
    const std::vector<Look> looks{
        {theme::Family::Classic, false, QColor(QStringLiteral("#e01b24"))},
        {theme::Family::MacOs, true,
         QColor(QString::fromStdString(ui::themes::colors(theme::Family::MacOs, true).at("danger")))},
        {theme::Family::Adwaita, false,
         QColor(QString::fromStdString(ui::themes::colors(theme::Family::Adwaita, false).at("danger")))},
    };
    for (const Look& look : looks) {
        CAPTURE(std::string(theme::id(look.family)), look.dark);
        ui::themes::apply(look.family, look.dark);
        const QRgb before = border();
        const int frame_before = text->frameWidth();
        CHECK(before != look.red.rgb());

        f.pane().button(QStringLiteral("preview-edit"))->click();
        REQUIRE(f.pane().editing());
        text->window()->activateWindow();  // a theme switch may take the activation (offscreen)
        text->setFocus(Qt::OtherFocusReason);
        QCoreApplication::processEvents();
        CHECK(text->hasFocus());
        CHECK(border() == look.red.rgb());  // focused: red, not the theme's focus colour
        f.pane().set_line_filter_open(true);  // the focus goes to the filter field: still red
        CHECK(border() == look.red.rgb());
        f.pane().set_line_filter_open(false);

        f.pane().button(QStringLiteral("preview-edit-cancel"))->click();  // no changes: no question
        REQUIRE_FALSE(f.pane().editing());
        CHECK(border() == before);
        CHECK(text->frameWidth() == frame_before);  // no frame left behind (Classic gets one only while editing)
    }
    ui::themes::apply(theme::Family::Classic, false);  // the next tests start from the default
}

// Asked for 2026-12-07 (exactly one level and a box as wide as its text since 2026-12-08).
TEST_CASE("a log file's level box shows the lines at one level, with the line filter too",
          "[ui][qt][preview][lines]") {
    Fixture f;
    write(f.dir / "a.log", "INFO start\nDEBUG cache\nERROR boom\n    at Main.run\nWARN slow\nINFO end\n");
    write(f.dir / "b.log", "TRACE x\nFATAL y\n");
    write(f.dir / "notes.txt", "ERROR not a log\nINFO\n");
    f.start();
    f.on();
    f.select("a.log");
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Text; }));
    QComboBox* box = f.pane().log_level_box();
    REQUIRE(box->isVisibleTo(&f.pane()));
    QStringList items;
    for (int i = 0; i < box->count(); ++i) {
        items << box->itemText(i);
    }
    CHECK(items == QStringList{"All", "Fatal", "Error", "Warning", "Info", "Debug", "Trace"});
    CHECK(box->currentText() == QStringLiteral("All"));
    CHECK(f.pane().log_level_count().isEmpty());

    // as wide as its text and the arrow, not stretched by the tool row
    QApplication::processEvents();
    CHECK(box->width() == box->sizeHint().width());
    CHECK(box->width() < box->fontMetrics().horizontalAdvance(QStringLiteral("Warning")) + 60);
    box->setCurrentIndex(box->findText(QStringLiteral("Error")));  // as picking it does
    CHECK(f.pane().text() == QStringLiteral("ERROR boom\n    at Main.run"));  // the stack trace goes along
    CHECK(f.pane().log_level_count() == QStringLiteral("2 of 6 lines"));
    box->setCurrentIndex(box->findText(QStringLiteral("Warning")));
    CHECK(f.pane().text() == QStringLiteral("WARN slow"));  // not the error above it
    box->setCurrentIndex(box->findText(QStringLiteral("Info")));
    CHECK(f.pane().text() == QStringLiteral("INFO start\nINFO end"));

    // with the line filter: lines that pass both
    f.pane().set_line_filter_open(true);
    f.pane().set_line_filter(QStringLiteral("s"));
    CHECK(f.pane().text() == QStringLiteral("INFO start"));
    CHECK(f.pane().line_filter_count() == QStringLiteral("1 of 6 lines"));
    f.pane().set_line_filter_open(false);

    // kept for the next log file; a file that isn't a log has no box and shows every line
    box->setCurrentIndex(box->findText(QStringLiteral("Fatal")));
    CHECK(f.pane().text().isEmpty());
    CHECK(f.pane().log_level_count() == QStringLiteral("0 of 6 lines"));
    f.select("b.log");
    REQUIRE(wait_for([&] { return f.pane().text() == QStringLiteral("FATAL y"); }));
    CHECK(box->currentText() == QStringLiteral("Fatal"));
    f.select("notes.txt");
    REQUIRE(wait_for([&] { return f.pane().text() == QStringLiteral("ERROR not a log\nINFO\n"); }));
    CHECK_FALSE(box->isVisibleTo(&f.pane()));
    CHECK(f.pane().log_level_count().isEmpty());

    // All shows every line again
    f.select("a.log");
    REQUIRE(wait_for([&] { return f.pane().log_level_count() == QStringLiteral("0 of 6 lines"); }));
    box->setCurrentIndex(0);
    CHECK(f.pane().text() == QStringLiteral("INFO start\nDEBUG cache\nERROR boom\n    at Main.run\nWARN slow\nINFO end\n"));
    CHECK(f.pane().log_level_count().isEmpty());
}

TEST_CASE("a quick edit never overwrites a file changed meanwhile, and cancelling puts the text back",
          "[ui][qt][preview][edit]") {
    Fixture f;
    write(f.dir / "a.txt", "original\n");
    f.start();
    f.on();
    f.select("a.txt");
    REQUIRE(wait_for([&] { return f.pane().text() == QStringLiteral("original\n"); }));
    f.pane().start_edit();
    auto* text = f.pane().findChild<QPlainTextEdit*>(QStringLiteral("preview-text"));
    QTest::keyClicks(text, QStringLiteral("mine "));
    write(f.dir / "a.txt", "someone else's\n");  // changed on disk while editing
    f.pane().button(QStringLiteral("preview-text-save"))->click();
    REQUIRE(wait_for([] { return QApplication::activeModalWidget() != nullptr; }));
    auto* message = QApplication::activeModalWidget()->findChild<QLabel*>(QStringLiteral("dialog-message"));
    if (message != nullptr) {
        CHECK(message->text().contains(QStringLiteral("changed since it was opened")));
    }
    qobject_cast<QDialog*>(QApplication::activeModalWidget())->reject();
    REQUIRE(wait_for([] { return QApplication::activeModalWidget() == nullptr; }));
    CHECK(read_all(f.dir / "a.txt") == "someone else's\n");  // theirs is kept
    CHECK(f.pane().editing());                               // and so is the edit
    CHECK(f.pane().has_unsaved_edits());

    // Escape in the editor asks like Cancel; it never closes the preview, and "Cancel" keeps the edit
    QTest::keyClick(text, Qt::Key_Escape);
    REQUIRE(answer_dialog("dialog-cancel"));
    CHECK(f.preview().enabled());
    CHECK(f.pane().has_unsaved_edits());

    // Cancel asks; "Cancel" keeps the edit, "Discard" puts the file's text back
    f.pane().button(QStringLiteral("preview-edit-cancel"))->click();
    REQUIRE(answer_dialog("dialog-cancel"));
    CHECK(f.pane().editing());
    f.pane().button(QStringLiteral("preview-edit-cancel"))->click();
    REQUIRE(answer_dialog("dialog-ok"));
    CHECK_FALSE(f.pane().editing());
    CHECK(f.pane().text() == QStringLiteral("original\n"));
    CHECK(text->isReadOnly());
}

TEST_CASE("switching the preview off or quitting asks before an unsaved edit is dropped", "[ui][qt][preview][edit]") {
    Fixture f;
    write(f.dir / "a.txt", "text\n");
    f.start();
    f.on();
    f.select("a.txt");
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Text; }));
    f.pane().start_edit();
    QTest::keyClicks(f.pane().findChild<QPlainTextEdit*>(QStringLiteral("preview-text")), QStringLiteral("x"));

    f.preview().set_enabled(false);
    REQUIRE(answer_dialog("dialog-cancel"));
    CHECK(f.preview().enabled());
    CHECK(f.pane().has_unsaved_edits());

    f.window->close();
    REQUIRE(answer_dialog("dialog-cancel"));
    CHECK(f.window->isVisible());
    CHECK(f.pane().has_unsaved_edits());

    f.preview().set_enabled(false);
    REQUIRE(answer_dialog("dialog-ok"));
    CHECK_FALSE(f.preview().enabled());
    CHECK(read_all(f.dir / "a.txt") == "text\n");  // nothing was saved
}

TEST_CASE("only whole text files with one kind of line end can be edited; Latin-1 stays Latin-1",
          "[ui][qt][preview][edit]") {
    Fixture f;
    // big.txt is longer than the whole file's limit: never all of it is read (Fixture resets the limit)
    ui::PreviewWindow::set_whole_text_limits_for_tests(0, preview::MAX_TEXT_BYTES + 5);
    write(f.dir / "mixed.txt", "a\r\nb\n");
    write(f.dir / "big.txt", std::string(preview::MAX_TEXT_BYTES + 10, 'x'));
    write(f.dir / "latin.txt", "caf\xE9\n");
    write(f.dir / "nbsp.txt", "a\xC2\xA0" "b\n");
    f.start();
    f.on();
    QToolButton* edit = f.pane().button(QStringLiteral("preview-edit"));

    f.select("mixed.txt");
    REQUIRE(wait_for([&] { return f.pane().text().startsWith(QStringLiteral("a")); }));
    CHECK_FALSE(edit->isEnabled());
    CHECK(edit->toolTip().contains(QStringLiteral("different ways")));

    f.select("big.txt");
    const QString cut = QString::fromStdString(pv::truncated_note(preview::MAX_TEXT_BYTES + 5));
    REQUIRE(wait_for([&] { return f.pane().text().startsWith(QStringLiteral("xxx")) && f.pane().text().endsWith(cut); }));
    CHECK_FALSE(edit->isEnabled());

    f.select("latin.txt");
    REQUIRE(wait_for([&] { return f.pane().text() == QStringLiteral("café\n"); }));
    REQUIRE(edit->isEnabled());
    edit->click();
    auto* text = f.pane().findChild<QPlainTextEdit*>(QStringLiteral("preview-text"));
    text->moveCursor(QTextCursor::Start);
    text->insertPlainText(QStringLiteral("\u00E0 "));  // QTest types ASCII only
    f.pane().button(QStringLiteral("preview-text-save"))->click();
    REQUIRE(wait_for([&] { return !f.pane().editing(); }));
    CHECK(read_all(f.dir / "latin.txt") == "\xE0 caf\xE9\n");

    // a non-breaking space in a line nobody touched stays one
    f.select("nbsp.txt");
    REQUIRE(wait_for([&] { return f.pane().text().startsWith(QStringLiteral("a")); }));
    edit->click();
    text->moveCursor(QTextCursor::End);
    QTest::keyClicks(text, QStringLiteral("c"));
    f.pane().button(QStringLiteral("preview-text-save"))->click();
    REQUIRE(wait_for([&] { return !f.pane().editing(); }));
    CHECK(read_all(f.dir / "nbsp.txt") == "a\xC2\xA0" "b\nc");
}

TEST_CASE("Properties windows are raised with the main window too", "[ui][qt][preview]") {
    Fixture f;
    write(f.dir / "a.txt");
    f.start();
    f.window->show_properties({f.dir / "a.txt"});
    const auto windows = f.window->properties_windows();
    REQUIRE(windows.size() == 1);
    auto* keep = ui::KeepAbove::of(windows[0]);
    REQUIRE(keep != nullptr);
    QEvent activate(QEvent::WindowActivate);
    QCoreApplication::sendEvent(f.window.get(), &activate);
    CHECK(keep->raised() == 1);
}

TEST_CASE("the mouse selects text in the text preview", "[ui][qt][preview]") {
    Fixture f;
    write(f.dir / "a.txt", "select this text with the mouse");
    f.start();
    f.on();
    f.select("a.txt");
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Text; }));
    auto* edit = f.pane().findChild<QPlainTextEdit*>(QStringLiteral("preview-text"));
    QWidget* v = edit->viewport();
    QTest::mousePress(v, Qt::LeftButton, Qt::NoModifier, QPoint(5, 8));
    QMouseEvent move(QEvent::MouseMove, QPointF(120, 8), v->mapToGlobal(QPointF(120, 8)), Qt::NoButton, Qt::LeftButton,
                     Qt::NoModifier);
    QCoreApplication::sendEvent(v, &move);
    QTest::mouseRelease(v, Qt::LeftButton, Qt::NoModifier, QPoint(120, 8));
    // diagnostics for Windows CI, where this failed after the icon font came in
    UNSCOPED_INFO("viewport " << v->width() << "x" << v->height() << ", font "
                              << QFontInfo(edit->font()).family().toStdString() << " advance(select) "
                              << edit->fontMetrics().horizontalAdvance(QStringLiteral("select")) << ", positions at 5 / 120: "
                              << edit->cursorForPosition(QPoint(5, 8)).position() << " / "
                              << edit->cursorForPosition(QPoint(120, 8)).position() << ", cursor "
                              << edit->textCursor().anchor() << "-" << edit->textCursor().position());
    CHECK(edit->textCursor().hasSelection());
    CHECK_FALSE(edit->textCursor().selectedText().isEmpty());
}

// ---- turning a picture and the image information ----

namespace {

/// A 2 x 1 PNG: red on the left, blue on the right (a turn shows where each went).
void write_two_pixels(const fs::path& p, const char* format) {
    QImage two(2, 1, QImage::Format_RGB32);
    two.setPixel(0, 0, qRgb(255, 0, 0));
    two.setPixel(1, 0, qRgb(0, 0, 255));
    REQUIRE(two.save(QString::fromStdString(p.string()), format));
}

std::size_t part_files(const fs::path& dir) {
    std::size_t n = 0;
    for (const auto& e : fs::directory_iterator(dir)) {
        n += e.path().filename().string().rfind(".fileem-", 0) == 0 ? 1 : 0;
    }
    return n;
}

QDialog* visible_dialog() {
    for (QWidget* w : QApplication::topLevelWidgets()) {
        if (auto* d = qobject_cast<QDialog*>(w); d != nullptr && d->isVisible()) {
            return d;
        }
    }
    return nullptr;
}

}  // namespace

TEST_CASE("the picture turns left and right in the preview; Save is offered only while it is turned", "[ui][qt][preview]") {
    Fixture f;
    write_bytes(f.dir / "a.png", fixtures::png(40, 20, 10, 20, 30));
    write_bytes(f.dir / "b.png", fixtures::png(10, 30, 1, 2, 3));
    f.start();
    f.on();
    f.select("a.png");
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Image; }));
    QToolButton* left = f.pane().button(QStringLiteral("preview-rotate-left"));
    QToolButton* right = f.pane().button(QStringLiteral("preview-rotate-right"));
    QToolButton* save = f.pane().button(QStringLiteral("preview-save"));
    REQUIRE(left != nullptr);
    REQUIRE(right != nullptr);
    REQUIRE(save != nullptr);
    CHECK(left->isVisibleTo(&f.pane()));  // shown for pictures only
    CHECK(save->isVisibleTo(&f.pane()));
    CHECK(left->isEnabled());
    CHECK(right->isEnabled());
    CHECK_FALSE(save->isEnabled());

    QTest::mouseClick(right, Qt::LeftButton);
    CHECK(f.pane().rotation() == 1);
    CHECK(f.pane().image().size() == QSize(20, 40));
    CHECK(save->isEnabled());
    QTest::mouseClick(left, Qt::LeftButton);
    CHECK(f.pane().rotation() == 0);
    CHECK(f.pane().image().size() == QSize(40, 20));
    CHECK_FALSE(save->isEnabled());  // back as the file is: nothing to save
    QTest::mouseClick(left, Qt::LeftButton);
    CHECK(f.pane().rotation() == 3);
    CHECK(save->isEnabled());

    // another file shows as it is: the turn of the last one is dropped
    f.select("b.png");
    REQUIRE(wait_for([&] { return f.pane().image().size() == QSize(10, 30); }));
    CHECK(f.pane().rotation() == 0);
    CHECK_FALSE(save->isEnabled());
}

TEST_CASE("saving a turned picture writes the file turned, in one step", "[ui][qt][preview]") {
    Fixture f;
    fs::create_directories(f.dir);
    write_two_pixels(f.dir / "two.png", "png");
    f.start();
    f.on();
    f.select("two.png");
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Image; }));
    QTest::mouseClick(f.pane().button(QStringLiteral("preview-rotate-right")), Qt::LeftButton);
    QToolButton* save = f.pane().button(QStringLiteral("preview-save"));
    REQUIRE(save->isEnabled());
    QTest::mouseClick(save, Qt::LeftButton);
    REQUIRE(wait_for([&] { return !f.preview().saving(); }));
    const QImage saved(QString::fromStdString((f.dir / "two.png").string()));
    REQUIRE(saved.size() == QSize(1, 2));
    CHECK(saved.pixel(0, 0) == qRgb(255, 0, 0));  // clockwise: the left pixel is on top
    CHECK(saved.pixel(0, 1) == qRgb(0, 0, 255));
    CHECK(part_files(f.dir) == 0);
    CHECK(f.pane().rotation() == 0);  // what shows is the file now
    CHECK_FALSE(save->isEnabled());
    CHECK(visible_dialog() == nullptr);
}

TEST_CASE("a save that fails says why and leaves the file as it was", "[ui][qt][preview]") {
    if (::geteuid() == 0) {
        SKIP("root writes read-only files");
    }
    Fixture f;
    fs::create_directories(f.dir);
    write_two_pixels(f.dir / "two.png", "png");
    fs::permissions(f.dir / "two.png", fs::perms::owner_read);
    f.start();
    f.on();
    f.select("two.png");
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Image; }));
    QTest::mouseClick(f.pane().button(QStringLiteral("preview-rotate-right")), Qt::LeftButton);
    QTest::mouseClick(f.pane().button(QStringLiteral("preview-save")), Qt::LeftButton);
    REQUIRE(wait_for([&] { return visible_dialog() != nullptr; }));
    QDialog* error = visible_dialog();
    bool says_access = false;
    for (QLabel* l : error->findChildren<QLabel*>()) {
        says_access = says_access || l->text().contains(QStringLiteral("Access denied"));
    }
    CHECK(says_access);
    error->reject();
    CHECK(QImage(QString::fromStdString((f.dir / "two.png").string())).size() == QSize(2, 1));
    CHECK(part_files(f.dir) == 0);
    CHECK(f.pane().rotation() == 1);  // still turned: the user can try again
    CHECK(f.pane().button(QStringLiteral("preview-save"))->isEnabled());
    fs::permissions(f.dir / "two.png", fs::perms::owner_read | fs::perms::owner_write);
}

TEST_CASE("a picture type that can't be saved turned still turns; its Save says why", "[ui][qt][preview]") {
    Fixture f;
    fs::create_directories(f.dir);
    write_two_pixels(f.dir / "two.ppm", "ppm");
    f.start();
    f.on();
    f.select("two.ppm");
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Image; }));
    QTest::mouseClick(f.pane().button(QStringLiteral("preview-rotate-right")), Qt::LeftButton);
    CHECK(f.pane().rotation() == 1);
    QToolButton* save = f.pane().button(QStringLiteral("preview-save"));
    CHECK_FALSE(save->isEnabled());
    CHECK(save->toolTip().contains(QStringLiteral("JPEG, PNG and BMP")));
}

TEST_CASE("the image information: a summary next to its button, the details in a popup", "[ui][qt][preview]") {
    Fixture f;
    write_bytes(f.dir / "a.png", fixtures::png(40, 20, 10, 20, 30));
    write(f.dir / "notes.txt", "text");
    f.start();
    f.on();
    f.select("a.png");
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Image; }));
    QToolButton* info = f.pane().button(QStringLiteral("preview-info"));
    REQUIRE(info != nullptr);
    CHECK(info->isVisible());
    CHECK(f.pane().info_summary().startsWith(QStringLiteral("40 × 20 · PNG · ")));
    auto* summary = f.pane().findChild<QLabel*>(QStringLiteral("preview-summary"));
    REQUIRE(summary != nullptr);
    CHECK(summary->isVisible());
    CHECK(summary->textFormat() == Qt::PlainText);
    // one row on the left: the tools, then the information button and its summary; no pan buttons
    QToolButton* zoom_out = f.pane().button(QStringLiteral("preview-zoom-out"));
    QToolButton* save = f.pane().button(QStringLiteral("preview-save"));
    CHECK(zoom_out->x() < 20);
    CHECK(info->x() > save->x());
    CHECK(summary->x() > info->x());
    for (QWidget* w : {static_cast<QWidget*>(save), static_cast<QWidget*>(info), static_cast<QWidget*>(summary)}) {
        CHECK(std::abs(w->mapTo(&f.pane(), w->rect().center()).y() - zoom_out->mapTo(&f.pane(), zoom_out->rect().center()).y()) <= 2);
    }
    CHECK(f.pane().button(QStringLiteral("preview-pan-left")) == nullptr);

    QTest::mouseClick(info, Qt::LeftButton);
    REQUIRE(wait_for([&] { return f.pane().info_popup() != nullptr && f.pane().info_popup()->isVisible(); }));
    QStringList texts;
    for (QLabel* l : f.pane().info_popup()->findChildren<QLabel*>()) {
        texts << l->text();
    }
    CHECK(texts.contains(QStringLiteral("Dimensions")));
    CHECK(texts.contains(QStringLiteral("40 × 20 pixels (0.0 megapixels)")));
    CHECK(texts.contains(QStringLiteral("File size")));
    f.pane().info_popup()->close();

    // text has no image information, and nothing to turn
    f.select("notes.txt");
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Text; }));
    CHECK_FALSE(info->isVisible());
    CHECK(f.pane().info_summary().isEmpty());
    CHECK_FALSE(f.pane().button(QStringLiteral("preview-rotate-right"))->isEnabled());
    // asked for 2026-12-08: no rotate or save-turned buttons at all for text, only for pictures
    CHECK_FALSE(f.pane().button(QStringLiteral("preview-rotate-left"))->isVisibleTo(&f.pane()));
    CHECK_FALSE(f.pane().button(QStringLiteral("preview-rotate-right"))->isVisibleTo(&f.pane()));
    CHECK_FALSE(f.pane().button(QStringLiteral("preview-save"))->isVisibleTo(&f.pane()));
}

namespace {

/// Whether the canvas's picture is mostly `colour` (0xRRGGBB; JPEG frames are a little off).
bool shows_colour(const PreviewPane& pane, std::uint32_t colour) {
    const QImage& img = pane.image();
    if (img.isNull()) {
        return false;
    }
    const QColor c = img.pixelColor(img.width() / 2, img.height() / 2);
    const auto near = [](int a, int b) { return std::abs(a - b) < 40; };
    return near(c.red(), static_cast<int>(colour >> 16 & 0xff)) && near(c.green(), static_cast<int>(colour >> 8 & 0xff)) &&
           near(c.blue(), static_cast<int>(colour & 0xff));
}

/// 3 s at 10 frames a second: a second red, a second green, a second blue.
fixtures::Bytes rgb_video() {
    std::vector<std::uint32_t> colours;
    for (const std::uint32_t c : {0xff0000u, 0x00ff00u, 0x0000ffu}) {
        colours.insert(colours.end(), 10, c);
    }
    return fixtures::mjpeg_avi(64, 48, 10, colours);
}

}  // namespace

TEST_CASE("a video plays in the preview: first frame, play, pause, seek and its information", "[ui][qt][preview][video]") {
    Fixture f;
    write_bytes(f.dir / "clip.avi", rgb_video());
    write(f.dir / "notes.txt", "text");
    f.start();
    f.on();
    f.select("clip.avi");
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Video; }));
    ui::VideoView* video = f.pane().video();
    CHECK(video->isVisible());
    // paused on its first frame, fitted like a picture
    REQUIRE(wait_for([&] { return shows_colour(f.pane(), 0xff0000); }));
    CHECK_FALSE(video->playing());
    CHECK(f.pane().image().size() == QSize(64, 48));
    CHECK(f.pane().button(QStringLiteral("preview-zoom-in"))->isEnabled());
    CHECK_FALSE(f.pane().button(QStringLiteral("preview-rotate-left"))->isVisibleTo(&f.pane()));  // turning is for pictures
    REQUIRE(wait_for([&] { return f.pane().info_summary().startsWith(QStringLiteral("64 × 48 · AVI · 0:03 · ")); }));
    bool has_duration = false;
    for (const auto& [label, value] : f.pane().info_rows()) {
        has_duration = has_duration || (label == QStringLiteral("Duration") && value == QStringLiteral("0:03"));
    }
    CHECK(has_duration);

    // play: the frames move on (green after a second)
    auto* play = video->findChild<QToolButton*>(QStringLiteral("preview-video-play"));
    REQUIRE(play != nullptr);
    QTest::mouseClick(play, Qt::LeftButton);
    REQUIRE(wait_for([&] { return video->playing(); }));
    CHECK(play->toolTip() == QStringLiteral("Pause"));
    REQUIRE(wait_for([&] { return shows_colour(f.pane(), 0x00ff00) && video->position() > 1000; }));
    QTest::mouseClick(play, Qt::LeftButton);
    REQUIRE(wait_for([&] { return !video->playing(); }));
    const auto time = video->findChild<QLabel*>(QStringLiteral("preview-video-time"));
    REQUIRE(time != nullptr);
    CHECK(time->text().endsWith(QStringLiteral(" / 0:03")));

    // a seek while paused shows that frame; a click on the picture plays
    video->seek(2500);
    REQUIRE(wait_for([&] { return shows_colour(f.pane(), 0x0000ff); }));
    QWidget* canvas = f.pane().findChild<QWidget*>(QStringLiteral("preview-canvas"));
    REQUIRE(canvas != nullptr);
    QTest::mouseClick(canvas, Qt::LeftButton, Qt::NoModifier, QPoint(5, 5));
    REQUIRE(wait_for([&] { return video->playing() || video->player()->mediaStatus() == QMediaPlayer::EndOfMedia; }));

    // another file stops it and hides the bar
    f.select("notes.txt");
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Text; }));
    CHECK_FALSE(video->is_open());
    CHECK_FALSE(video->playing());
    CHECK_FALSE(video->isVisible());
    CHECK(video->player()->source().isEmpty());
}

TEST_CASE("a file that isn't a playable video says so", "[ui][qt][preview][video]") {
    Fixture f;
    write(f.dir / "broken.mp4", std::string(4096, 'x'));
    f.start();
    f.on();
    f.select("broken.mp4");
    REQUIRE(wait_for([&] { return f.pane().message().contains(QStringLiteral("Cannot play this video")); }));
    CHECK(f.pane().message().startsWith(QStringLiteral("broken.mp4\n")));
    CHECK_FALSE(f.pane().video()->is_open());
    CHECK_FALSE(f.pane().video()->isVisible());
}

TEST_CASE("switching the preview off pauses its video", "[ui][qt][preview][video]") {
    Fixture f;
    write_bytes(f.dir / "clip.avi", rgb_video());
    f.start();
    f.on();
    f.select("clip.avi");
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Video && !f.pane().image().isNull(); }));
    f.pane().video()->play();
    REQUIRE(wait_for([&] { return f.pane().video()->playing(); }));
    f.preview().set_enabled(false);
    REQUIRE(wait_for([&] { return !f.pane().video()->playing(); }));
}

namespace {

/// 3 s of a 1 kHz tone, stereo at 44.1 kHz, with tags.
fixtures::Bytes tagged_tone() {
    return fixtures::wav(44100, 2, 3.0, 1000,
                         {{"INAM", "Test Tone"}, {"IART", "Fixture Band"}, {"IPRD", "Signals"}, {"ICRD", "1987-05-01"}});  // a bare year Qt's player reads as no date
}

QString info_value(PreviewPane& pane, const QString& label) {
    for (const auto& [l, v] : pane.info_rows()) {
        if (l == label) {
            return v;
        }
    }
    return {};
}

}  // namespace

TEST_CASE("a music file plays in the preview: its tags, the visualiser and its information", "[ui][qt][preview][audio]") {
    Fixture f;
    write_bytes(f.dir / "tone.wav", tagged_tone());
    write(f.dir / "notes.txt", "text");
    f.start();
    f.on();
    f.select("tone.wav");
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Audio; }));
    ui::AudioView* audio = f.pane().audio();
    CHECK(audio->isVisible());
    CHECK_FALSE(f.pane().video()->isVisible());
    // opened paused; the tags head it
    REQUIRE(wait_for([&] { return audio->heading() == QStringLiteral("Test Tone"); }));
    CHECK(audio->subheading() == QStringLiteral("Fixture Band · Signals · 1987"));
    CHECK_FALSE(audio->playing());
    CHECK_FALSE(f.pane().button(QStringLiteral("preview-zoom-in"))->isEnabled());  // nothing to zoom
    CHECK_FALSE(f.pane().button(QStringLiteral("preview-actual"))->isEnabled());
    REQUIRE(wait_for([&] { return f.pane().info_summary().startsWith(QStringLiteral("WAV · 0:03 · ")); }));
    CHECK(info_value(f.pane(), QStringLiteral("Title")) == QStringLiteral("Test Tone"));
    CHECK(info_value(f.pane(), QStringLiteral("Artist")) == QStringLiteral("Fixture Band"));
    CHECK(info_value(f.pane(), QStringLiteral("Duration")) == QStringLiteral("0:03"));

    // the visualiser is on by default, still while nothing plays
    ui::SpectrumView* bars = audio->spectrum();
    CHECK(audio->visualiser());
    CHECK(bars->isVisible());
    CHECK_FALSE(bars->animating());

    // play: the 1 kHz band rises, and the samples tell the rate and channels
    auto* play = audio->findChild<QToolButton*>(QStringLiteral("preview-audio-play"));
    REQUIRE(play != nullptr);
    QTest::mouseClick(play, Qt::LeftButton);
    REQUIRE(wait_for([&] { return audio->playing(); }));
    CHECK(play->toolTip() == QStringLiteral("Pause"));
    const auto& analyzer = bars->analyzer();
    const auto loudest = [&] {
        const auto& l = analyzer.levels();
        return static_cast<int>(std::max_element(l.begin(), l.end()) - l.begin());
    };
    REQUIRE(wait_for([&] { return bars->animating() && analyzer.rate() == 44100 && analyzer.levels()[static_cast<std::size_t>(loudest())] > 0.8f; }));
    const auto [low, high] = analyzer.band_range(loudest());
    CHECK(low <= 1000);
    CHECK(high > 1000);
    REQUIRE(wait_for([&] { return info_value(f.pane(), QStringLiteral("Sample rate")) == QStringLiteral("44.1 kHz"); }));
    CHECK(info_value(f.pane(), QStringLiteral("Channels")) == QStringLiteral("Stereo"));

    // the button turns the visualiser off: hidden, nothing analysed or drawn
    auto* toggle = audio->findChild<QToolButton*>(QStringLiteral("preview-audio-visualiser"));
    REQUIRE(toggle != nullptr);
    CHECK(toggle->isChecked());
    CHECK(toggle->toolTip() == QStringLiteral("Hide the visualiser"));
    QTest::mouseClick(toggle, Qt::LeftButton);
    CHECK_FALSE(audio->visualiser());
    CHECK_FALSE(toggle->isChecked());
    CHECK(toggle->toolTip() == QStringLiteral("Show the visualiser"));
    CHECK_FALSE(bars->isVisible());
    CHECK_FALSE(bars->animating());
    QTest::qWait(150);
    CHECK_FALSE(bars->animating());  // the music plays on, the bars stay still
    CHECK(audio->playing());
    CHECK(analyzer.settled());
    // and on again while it plays
    QTest::mouseClick(toggle, Qt::LeftButton);
    CHECK(bars->isVisible());
    REQUIRE(wait_for([&] { return bars->animating() && !analyzer.settled(); }));

    // paused: the bars fall back and the animation stops
    QTest::mouseClick(play, Qt::LeftButton);
    REQUIRE(wait_for([&] { return !audio->playing(); }));
    REQUIRE(wait_for([&] { return !bars->animating(); }, 5000));
    CHECK(analyzer.settled());
    const auto time = audio->findChild<QLabel*>(QStringLiteral("preview-audio-time"));
    REQUIRE(time != nullptr);
    CHECK(time->text().endsWith(QStringLiteral(" / 0:03")));

    // another file stops it
    f.select("notes.txt");
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Text; }));
    CHECK_FALSE(audio->is_open());
    CHECK_FALSE(audio->playing());
    CHECK_FALSE(audio->isVisible());
    CHECK(audio->player()->source().isEmpty());
}

TEST_CASE("a music file without tags is headed by its name", "[ui][qt][preview][audio]") {
    Fixture f;
    write_bytes(f.dir / "plain.wav", fixtures::wav(22050, 1, 1.0, 440));
    f.start();
    f.on();
    f.select("plain.wav");
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Audio; }));
    REQUIRE(wait_for([&] { return f.pane().info_summary().startsWith(QStringLiteral("WAV · 0:01")); }));
    CHECK(f.pane().audio()->heading() == QStringLiteral("plain.wav"));
    CHECK(f.pane().audio()->subheading().isEmpty());
    CHECK(f.pane().audio()->cover().isNull());
    f.pane().audio()->play();
    REQUIRE(wait_for([&] { return info_value(f.pane(), QStringLiteral("Channels")) == QStringLiteral("Mono"); }));
    CHECK(info_value(f.pane(), QStringLiteral("Sample rate")) == QStringLiteral("22.1 kHz"));
}

TEST_CASE("the visualiser's choice holds for the next file and the next start", "[ui][qt][preview][audio]") {
    Fixture f;
    write_bytes(f.dir / "a.wav", fixtures::wav(8000, 1, 1.0, 440));
    write_bytes(f.dir / "b.wav", fixtures::wav(8000, 1, 1.0, 880));
    f.start();
    f.on();
    f.select("a.wav");
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Audio; }));
    auto* toggle = f.pane().audio()->findChild<QToolButton*>(QStringLiteral("preview-audio-visualiser"));
    REQUIRE(toggle != nullptr);
    QTest::mouseClick(toggle, Qt::LeftButton);
    CHECK_FALSE(f.pane().audio()->visualiser());
    f.select("b.wav");
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Audio && f.pane().audio()->is_open() &&
                                  f.pane().audio()->heading() == QStringLiteral("b.wav"); }));
    CHECK_FALSE(f.pane().audio()->visualiser());
    CHECK_FALSE(f.pane().audio()->spectrum()->isVisible());
    f.window.reset();
    CHECK_FALSE(Session::load(f.session_file)->get_bool("preview.visualiser", true));
    f.start();
    REQUIRE(wait_for([&] { return f.preview().enabled(); }));
    CHECK_FALSE(f.pane().audio()->visualiser());
    // and on again: saved as on
    f.pane().audio()->findChild<QToolButton*>(QStringLiteral("preview-audio-visualiser"))->click();
    CHECK(f.pane().audio()->visualiser());
    f.window.reset();
    CHECK(Session::load(f.session_file)->get_bool("preview.visualiser", false));
}

TEST_CASE("a file that isn't playable music says so", "[ui][qt][preview][audio]") {
    Fixture f;
    write(f.dir / "broken.mp3", std::string(4096, 'x'));
    f.start();
    f.on();
    f.select("broken.mp3");
    REQUIRE(wait_for([&] { return f.pane().message().contains(QStringLiteral("Cannot play this file")); }));
    CHECK(f.pane().message().startsWith(QStringLiteral("broken.mp3\n")));
    CHECK_FALSE(f.pane().audio()->is_open());
    CHECK_FALSE(f.pane().audio()->isVisible());
}

TEST_CASE("switching the preview off pauses its music", "[ui][qt][preview][audio]") {
    Fixture f;
    write_bytes(f.dir / "tone.wav", fixtures::wav(8000, 1, 5.0, 440));
    f.start();
    f.on();
    f.select("tone.wav");
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Audio; }));
    f.pane().audio()->play();
    REQUIRE(wait_for([&] { return f.pane().audio()->playing(); }));
    f.preview().set_enabled(false);
    REQUIRE(wait_for([&] { return !f.pane().audio()->playing(); }));
    CHECK_FALSE(f.pane().audio()->spectrum()->animating());
}

TEST_CASE("a tracker module plays in the preview: its facts, the visualiser, and to its end", "[ui][qt][preview][audio][module]") {
    Fixture f;
    write_bytes(f.dir / "klisje.mod", fixtures::protracker_mod("Klisje paa klisje", 32));  // 3.84 s
    write(f.dir / "notes.txt", "text");
    f.start();
    f.on();
    f.select("klisje.mod");
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Audio && f.pane().audio()->is_module(); }));
    ui::AudioView* audio = f.pane().audio();
    CHECK(audio->isVisible());
    CHECK(audio->heading() == QStringLiteral("Klisje paa klisje"));
    CHECK(audio->subheading().contains(QStringLiteral("ProTracker")));
    CHECK_FALSE(audio->playing());
    CHECK(audio->duration() >= 3800);
    CHECK_FALSE(audio->module_player()->audible());  // tests: no sound device, played by the clock
    CHECK(f.pane().info_summary().startsWith(QStringLiteral("MOD · 0:03 · 4 channels · ")));
    CHECK(info_value(f.pane(), QStringLiteral("Title")) == QStringLiteral("Klisje paa klisje"));
    CHECK(info_value(f.pane(), QStringLiteral("Format")).contains(QStringLiteral("ProTracker")));
    CHECK(info_value(f.pane(), QStringLiteral("Channels")) == QStringLiteral("4"));
    CHECK(info_value(f.pane(), QStringLiteral("Patterns")) == QStringLiteral("1"));
    CHECK_FALSE(info_value(f.pane(), QStringLiteral("Samples")).isEmpty());
    CHECK(info_value(f.pane(), QStringLiteral("Sample rate")).isEmpty());  // rendered by us: not the file's

    // play: in time, and the samples heard reach the visualiser (a square wave at 259 Hz)
    auto* play = audio->findChild<QToolButton*>(QStringLiteral("preview-audio-play"));
    REQUIRE(play != nullptr);
    QTest::mouseClick(play, Qt::LeftButton);
    REQUIRE(wait_for([&] { return audio->playing(); }));
    CHECK(play->toolTip() == QStringLiteral("Pause"));
    ui::SpectrumView* bars = audio->spectrum();
    const auto& analyzer = bars->analyzer();
    const auto loudest = [&] {
        const auto& l = analyzer.levels();
        return static_cast<int>(std::max_element(l.begin(), l.end()) - l.begin());
    };
    REQUIRE(wait_for([&] { return bars->animating() && analyzer.rate() == ui::ModulePlayer::RATE &&
                                  analyzer.levels()[static_cast<std::size_t>(loudest())] > 0.6f; }));
    const auto [low, high] = analyzer.band_range(loudest());
    CHECK(low <= 340);   // the fundamental, give or take a band (as the analysis's own tests allow down there)
    CHECK(high >= 200);
    REQUIRE(wait_for([&] { return audio->position() >= 300; }));
    CHECK(audio->position() < 3000);  // not faster than time

    // paused: it stays where it was
    QTest::mouseClick(play, Qt::LeftButton);
    REQUIRE(wait_for([&] { return !audio->playing(); }));
    const qint64 at = audio->position();
    QTest::qWait(200);
    CHECK(audio->position() == at);
    REQUIRE(wait_for([&] { return !bars->animating(); }, 5000));

    // near the end and on: it plays to its end, stops there, and plays again from the start
    audio->seek(3400);
    CHECK(std::abs(audio->position() - 3400) < 200);
    audio->play();
    REQUIRE(wait_for([&] { return !audio->playing(); }, 5000));
    CHECK(audio->module_player()->at_end());
    CHECK(audio->position() == audio->duration());
    const auto time = audio->findChild<QLabel*>(QStringLiteral("preview-audio-time"));
    REQUIRE(time != nullptr);
    CHECK(time->text() == QStringLiteral("0:03 / 0:03"));
    audio->play();
    REQUIRE(wait_for([&] { return audio->playing(); }));
    CHECK(audio->position() < 1000);

    // another file stops it
    f.select("notes.txt");
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Text; }));
    CHECK_FALSE(audio->is_open());
    CHECK_FALSE(audio->is_module());
    CHECK_FALSE(audio->playing());
    CHECK_FALSE(audio->module_player()->is_open());
}

TEST_CASE("an OctaMED module and an Amiga-named module play", "[ui][qt][preview][audio][module]") {
    Fixture f;
    write_bytes(f.dir / "song.med", fixtures::octamed_mmd0(32));
    write_bytes(f.dir / "MOD.Klisje", fixtures::protracker_mod("prefixed", 16));
    f.start();
    f.on();
    f.select("song.med");
    REQUIRE(wait_for([&] { return f.pane().audio()->is_module(); }));
    CHECK(f.pane().audio()->heading() == QStringLiteral("song.med"));  // no title: its name
    CHECK(info_value(f.pane(), QStringLiteral("Format")).contains(QStringLiteral("OctaMED")));
    f.pane().audio()->play();
    REQUIRE(wait_for([&] { return f.pane().audio()->position() > 100; }));
    f.select("MOD.Klisje");
    REQUIRE(wait_for([&] { return f.pane().audio()->is_module() && f.pane().audio()->heading() == QStringLiteral("prefixed"); }));
    CHECK_FALSE(f.pane().audio()->playing());  // the next file opens paused
    CHECK(info_value(f.pane(), QStringLiteral("Format")).contains(QStringLiteral("ProTracker")));
}

TEST_CASE("a file that isn't a module says so", "[ui][qt][preview][audio][module]") {
    Fixture f;
    write(f.dir / "broken.xm", std::string(4096, 'x'));
    f.start();
    f.on();
    f.select("broken.xm");
    REQUIRE(wait_for([&] { return f.pane().message().contains(QStringLiteral("Cannot play this module")); }));
    CHECK(f.pane().message().startsWith(QStringLiteral("broken.xm\n")));
    CHECK(f.pane().message().contains(QStringLiteral("not a module this player knows")));
    CHECK_FALSE(f.pane().audio()->is_open());
    CHECK_FALSE(f.pane().audio()->isVisible());
}

TEST_CASE("switching the preview off pauses its module", "[ui][qt][preview][audio][module]") {
    Fixture f;
    write_bytes(f.dir / "long.mod", fixtures::protracker_mod("long", 64));
    f.start();
    f.on();
    f.select("long.mod");
    REQUIRE(wait_for([&] { return f.pane().audio()->is_module(); }));
    f.pane().audio()->play();
    REQUIRE(wait_for([&] { return f.pane().audio()->playing(); }));
    f.preview().set_enabled(false);
    REQUIRE(wait_for([&] { return !f.pane().audio()->playing(); }));
    CHECK(f.pane().audio()->module_player()->is_open());  // paused, not closed
}

TEST_CASE("a C64 SID tune plays in the preview: its facts, its songs, no length", "[ui][qt][preview][audio][sid]") {
    Fixture f;
    write_bytes(f.dir / "tone.sid", fixtures::psid("Test Tone", "Fixture Composer", "1986 Fixture Soft", 3));
    write(f.dir / "notes.txt", "text");
    f.start();
    f.on();
    f.select("tone.sid");
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Audio && f.pane().audio()->is_sid(); }));
    ui::AudioView* audio = f.pane().audio();
    CHECK_FALSE(audio->is_module());
    CHECK(audio->heading() == QStringLiteral("Test Tone"));
    CHECK(audio->subheading() == QStringLiteral("Fixture Composer · PSID · 1986"));
    CHECK_FALSE(audio->playing());
    CHECK(audio->duration() == 0);  // a SID tune plays until it is stopped
    CHECK(f.pane().info_summary().startsWith(QStringLiteral("SID · 3 songs · ")));
    CHECK(info_value(f.pane(), QStringLiteral("Artist")) == QStringLiteral("Fixture Composer"));
    CHECK(info_value(f.pane(), QStringLiteral("Released")) == QStringLiteral("1986 Fixture Soft"));
    CHECK(info_value(f.pane(), QStringLiteral("Format")) == QStringLiteral("PSID"));
    CHECK(info_value(f.pane(), QStringLiteral("SID chip")) == QStringLiteral("MOS 6581"));
    CHECK(info_value(f.pane(), QStringLiteral("Clock")) == QStringLiteral("PAL"));
    CHECK(info_value(f.pane(), QStringLiteral("Song")) == QStringLiteral("1 of 3"));
    CHECK(info_value(f.pane(), QStringLiteral("Duration")).isEmpty());

    // no length: the slider rests and the time is the time played
    auto* slider = audio->findChild<QSlider*>(QStringLiteral("preview-audio-position"));
    auto* time = audio->findChild<QLabel*>(QStringLiteral("preview-audio-time"));
    auto* previous = audio->findChild<QToolButton*>(QStringLiteral("preview-audio-previous-song"));
    auto* next = audio->findChild<QToolButton*>(QStringLiteral("preview-audio-next-song"));
    auto* song = audio->findChild<QLabel*>(QStringLiteral("preview-audio-song"));
    REQUIRE((slider && time && previous && next && song));
    CHECK_FALSE(slider->isEnabled());
    CHECK(time->text() == QStringLiteral("0:00"));
    CHECK(previous->isVisible());
    CHECK(next->isVisible());
    CHECK(song->text() == QStringLiteral("1 / 3"));
    CHECK(next->toolTip() == QStringLiteral("Next song"));

    // play: the emulated SID's 255 Hz pulse reaches the visualiser
    audio->play();
    REQUIRE(wait_for([&] { return audio->playing(); }));
    ui::SpectrumView* bars = audio->spectrum();
    const auto& analyzer = bars->analyzer();
    const auto loudest = [&] {
        const auto& l = analyzer.levels();
        return static_cast<int>(std::max_element(l.begin(), l.end()) - l.begin());
    };
    REQUIRE(wait_for([&] { return analyzer.rate() == ui::ModulePlayer::RATE &&
                                  analyzer.levels()[static_cast<std::size_t>(loudest())] > 0.5f; }, 8000));
    const auto [low, high] = analyzer.band_range(loudest());
    CHECK(low <= 340);
    CHECK(high >= 200);
    REQUIRE(wait_for([&] { return time->text() == QStringLiteral("0:01"); }, 8000));  // shown a few times a second
    CHECK(audio->position() >= 1000);

    // the next song: from its start, playing on; the information follows
    QTest::mouseClick(next, Qt::LeftButton);
    CHECK(audio->song() == 1);
    CHECK(song->text() == QStringLiteral("2 / 3"));
    CHECK(audio->position() < 500);
    CHECK(audio->playing());
    REQUIRE(wait_for([&] { return info_value(f.pane(), QStringLiteral("Song")) == QStringLiteral("2 of 3"); }));
    // the previous one twice: round to the last
    QTest::mouseClick(previous, Qt::LeftButton);
    QTest::mouseClick(previous, Qt::LeftButton);
    CHECK(song->text() == QStringLiteral("3 / 3"));
    CHECK(audio->playing());

    // another file stops it
    f.select("notes.txt");
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Text; }));
    CHECK_FALSE(audio->is_open());
    CHECK_FALSE(audio->is_sid());
    CHECK_FALSE(audio->module_player()->is_open());
}

TEST_CASE("a SID tune with one song has no song buttons; one that isn't says so", "[ui][qt][preview][audio][sid]") {
    Fixture f;
    write_bytes(f.dir / "one.sid", fixtures::psid("", "", "", 1));
    write(f.dir / "broken.sid", std::string(300, 'x'));
    f.start();
    f.on();
    f.select("one.sid");
    REQUIRE(wait_for([&] { return f.pane().audio()->is_sid(); }));
    CHECK(f.pane().audio()->heading() == QStringLiteral("one.sid"));  // no title: its name
    CHECK_FALSE(f.pane().audio()->findChild<QToolButton*>(QStringLiteral("preview-audio-next-song"))->isVisible());
    CHECK(info_value(f.pane(), QStringLiteral("Song")).isEmpty());
    f.select("broken.sid");
    REQUIRE(wait_for([&] { return f.pane().message().contains(QStringLiteral("Cannot play this SID tune")); }));
    CHECK(f.pane().message().startsWith(QStringLiteral("broken.sid\n")));
    CHECK_FALSE(f.pane().audio()->is_open());
}

// Needs a sound device, so it is hidden and run by hand (it plays muted: nothing is heard):
//   build/<preset>/tests/unit/fileem_unit_tests "[.sound]"
// The other tests play modules by the player's clock; only this one goes through a QAudioSink.
TEST_CASE("a module plays through the sound device, muted", "[.sound]") {
    testing::qt_app();
    if (QMediaDevices::defaultAudioOutput().isNull()) {
        SKIP("no sound device");
    }
    ui::AudioView::set_silent_for_tests(false);
    struct Restore {
        ~Restore() { ui::AudioView::set_silent_for_tests(true); }
    } restore;
    ui::AudioView view;
    view.resize(400, 300);
    view.show();
    view.set_muted(true);
    const fixtures::Bytes bytes = fixtures::protracker_mod("sound", 16);  // 1.92 s
    std::string error;
    view.open_module(tracker::Module::load(std::span(bytes.data(), bytes.size()), error), QStringLiteral("sound.mod"));
    REQUIRE(view.is_module());
    REQUIRE(view.module_player()->audible());
    QElapsedTimer clock;
    clock.start();
    view.play();
    REQUIRE(wait_for([&] { return view.position() >= 500; }, 5000));
    // the sink's count of what it played: in time, give or take its buffer
    CHECK(clock.elapsed() >= 400);
    REQUIRE(wait_for([&] { return view.spectrum()->animating() && !view.spectrum()->analyzer().settled(); }));
    // paused, moved and played on: the sink starts again from there
    view.pause();
    view.seek(1000);
    CHECK(std::abs(view.position() - 1000) < 150);
    view.play();
    REQUIRE(wait_for([&] { return view.position() >= 1300; }, 3000));
    REQUIRE(wait_for([&] { return view.module_player()->at_end(); }, 6000));
    CHECK(clock.elapsed() >= 1200);
    CHECK(view.position() == view.duration());
    view.play();  // again from the start, then away
    REQUIRE(wait_for([&] { return view.playing(); }));
    view.close();
    CHECK_FALSE(view.playing());
}

TEST_CASE("the visualiser's bars fall at their own pace and stop the timer when down", "[ui][qt][preview][audio]") {
    testing::qt_app();
    ui::SpectrumView view;
    view.resize(200, 100);
    std::vector<float> tone(spectrum::WINDOW);
    for (std::size_t i = 0; i < tone.size(); ++i) {
        tone[i] = static_cast<float>(std::sin(6.283185307179586 * 1000.0 * static_cast<double>(i) / 44100));
    }
    view.push(tone, 1, 44100);  // hidden: ignored
    CHECK(view.analyzer().settled());
    CHECK_FALSE(view.animating());
    view.show();
    REQUIRE(QTest::qWaitForWindowExposed(&view));
    view.push(tone, 1, 44100);
    CHECK(view.animating());
    view.step_for_tests(0.03);
    CHECK(*std::max_element(view.analyzer().levels().begin(), view.analyzer().levels().end()) > 0.9f);
    view.silence();
    CHECK(view.animating());  // falling
    for (int i = 0; i < 40 && view.animating(); ++i) {
        view.step_for_tests(0.1);
    }
    CHECK_FALSE(view.animating());
    CHECK(view.analyzer().settled());
    view.push(tone, 1, 44100);
    CHECK(view.animating());
    view.hide();  // hidden: stops and forgets
    CHECK_FALSE(view.animating());
    CHECK(view.analyzer().settled());
}

TEST_CASE("a paused video's frame is saved as a picture next to it, never over another file", "[ui][qt][preview][video]") {
    Fixture f;
    write_bytes(f.dir / "clip.avi", rgb_video());
    f.start();
    f.on();
    f.select("clip.avi");
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Video && shows_colour(f.pane(), 0xff0000); }));
    ui::VideoView* video = f.pane().video();
    auto* snapshot = video->findChild<QToolButton*>(QStringLiteral("preview-video-snapshot"));
    REQUIRE(snapshot != nullptr);
    CHECK(snapshot->isEnabled());  // paused on the first frame
    CHECK(snapshot->toolTip() == QStringLiteral("Save this frame as a picture"));

    // while it plays there is no frame to keep
    video->play();
    REQUIRE(wait_for([&] { return video->playing(); }));
    CHECK_FALSE(snapshot->isEnabled());
    video->pause();
    REQUIRE(wait_for([&] { return !video->playing(); }));

    // paused on the blue second: the frame is saved as "clip frame 0-02.png", pixel for pixel what shows
    video->seek(2500);
    REQUIRE(wait_for([&] { return shows_colour(f.pane(), 0x0000ff) && snapshot->isEnabled(); }));
    QTest::mouseClick(snapshot, Qt::LeftButton);
    const fs::path saved = f.dir / "clip frame 0-02.png";
    REQUIRE(wait_for([&] { return fs::exists(saved) && snapshot->isEnabled(); }));
    const QImage picture(QString::fromStdString(fileem::fs_util::to_utf8(saved)), "PNG");
    REQUIRE(!picture.isNull());
    CHECK(picture.size() == QSize(64, 48));
    CHECK(picture.convertToFormat(QImage::Format_RGB32) == f.pane().image().convertToFormat(QImage::Format_RGB32));
    CHECK(video->note() == QStringLiteral("Saved as clip frame 0-02.png"));

    // again at the same moment: a new name, the first picture untouched
    const auto first_size = fs::file_size(saved);
    QTest::mouseClick(snapshot, Qt::LeftButton);
    REQUIRE(wait_for([&] { return fs::exists(f.dir / "clip frame 0-02 (2).png") && snapshot->isEnabled(); }));
    CHECK(fs::file_size(saved) == first_size);
    CHECK(video->note() == QStringLiteral("Saved as clip frame 0-02 (2).png"));
    for (const auto& e : fs::directory_iterator(f.dir)) {
        CHECK(e.path().filename().string().rfind(".fileem-", 0) != 0);  // no temp file left
    }
    CHECK(video->is_open());  // still paused on the same frame
    CHECK_FALSE(video->playing());
}

TEST_CASE("text has a word wrap button, off by default, kept for the next text and hidden for pictures",
          "[ui][qt][preview]") {
    Fixture f;
    write(f.dir / "a.txt", std::string(400, 'x') + " " + std::string(400, 'y'));
    write(f.dir / "b.txt", "more text");
    f.start();
    f.on();
    f.select("a.txt");
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Text; }));
    QToolButton* wrap = f.pane().button(QStringLiteral("preview-wrap"));
    REQUIRE(wrap != nullptr);
    CHECK(wrap->isVisibleTo(&f.pane()));
    CHECK_FALSE(wrap->isChecked());
    CHECK_FALSE(f.pane().text_wraps());
    QCoreApplication::processEvents();
    CHECK(f.pane().h_bar()->maximum() > 0);  // a long line runs on

    wrap->click();
    CHECK(wrap->isChecked());
    CHECK(f.pane().text_wraps());
    REQUIRE(wait_for([&] { return f.pane().h_bar()->maximum() == 0; }));  // nothing to scroll sideways

    f.select("b.txt");
    REQUIRE(wait_for([&] { return f.pane().text() == QStringLiteral("more text"); }));
    CHECK(f.pane().text_wraps());  // the choice stays for the next file

    f.pane().show_image(QImage(8, 8, QImage::Format_RGB32));
    CHECK_FALSE(wrap->isVisibleTo(&f.pane()));
}

TEST_CASE("a PDF shows its pages fitted to the width, zooms, and gives its facts; a damaged one says so",
          "[ui][qt][preview]") {
    Fixture f;
    write_bytes(f.dir / "doc.pdf", fixtures::pdf(3, "Quarterly report"));
    write_bytes(f.dir / "broken.pdf", fixtures::text("%PDF-1.4\nnot really a pdf"));
    write(f.dir / "a.txt", "text");
    f.start();
    f.on();
    f.select("doc.pdf");
    REQUIRE(wait_for([&] { return f.pane().pdf_pages() == 3; }));
    CHECK(f.pane().content() == PreviewPane::Content::Pdf);
    CHECK(f.pane().info_summary() == QStringLiteral("3 pages"));
    bool titled = false;
    for (const auto& [label, value] : f.pane().info_rows()) {
        titled = titled || (label == QStringLiteral("Title") && value == QStringLiteral("Quarterly report"));
    }
    CHECK(titled);
    // fitted: the page fills the width, so nothing scrolls sideways; the pages run on below
    QCoreApplication::processEvents();
    CHECK(f.pane().h_bar()->maximum() == 0);
    CHECK(f.pane().v_bar()->maximum() > 0);
    const double fit = f.pane().zoom();
    f.pane().button(QStringLiteral("preview-zoom-in"))->click();
    CHECK(f.pane().zoom() == Catch::Approx(fit * pv::ZOOM_STEP));
    CHECK(f.pane().pdf_view()->zoomFactor() == Catch::Approx(fit * pv::ZOOM_STEP));
    f.pane().button(QStringLiteral("preview-fit"))->click();
    CHECK(f.pane().zoom() == Catch::Approx(fit));

    f.select("broken.pdf");
    REQUIRE(wait_for([&] { return f.pane().message() == QStringLiteral("Cannot show this PDF."); }));
    CHECK(f.pane().pdf_pages() == 0);

    f.select("doc.pdf");
    REQUIRE(wait_for([&] { return f.pane().pdf_pages() == 3; }));
    f.select("a.txt");  // another kind lets the document go
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Text; }));
    CHECK(f.pane().pdf_pages() == 0);
    CHECK(f.pane().info_summary().isEmpty());
}

TEST_CASE("a PDF of any size is shown: no size limit", "[ui][qt][preview]") {
    ui::PreviewWindow::set_free_memory_for_tests(4ull << 30);  // whatever else runs on this machine
    // 260 MB, past the 256 MB the preview once read at most ("Too large to preview."); the padding is a hole in the
    // file (a comment of zero bytes), so the disk isn't filled
    Fixture f;
    constexpr std::uint64_t padding = 260ull << 20;
    const auto parts = fixtures::pdf_padded(2, padding, "Big one");
    {
        std::ofstream out(f.dir / "big.pdf", std::ios::binary);
        out.write(reinterpret_cast<const char*>(parts.head.data()), static_cast<std::streamsize>(parts.head.size()));
        out.seekp(static_cast<std::streamoff>(parts.head.size() + padding));
        out.write(reinterpret_cast<const char*>(parts.tail.data()), static_cast<std::streamsize>(parts.tail.size()));
    }
    REQUIRE(fs::file_size(f.dir / "big.pdf") > (256ull << 20));
    f.start();
    f.on();
    f.select("big.pdf");
    REQUIRE(f.settled());  // the file is read
    REQUIRE(wait_for([&] { return f.pane().pdf_pages() == 2 || !f.pane().message().isEmpty(); }));
    INFO(f.pane().message().toStdString());
    CHECK(f.pane().pdf_pages() == 2);
    CHECK(f.pane().content() == PreviewPane::Content::Pdf);
}

TEST_CASE("an Outlook message previews as text: its header lines and body; a damaged one says so", "[ui][qt][preview]") {
    Fixture f;
    fixtures::MsgSpec m;
    m.subject = "Lunch";
    m.from_name = "Ann";
    m.from_address = "ann@example.com";
    m.to = "Bob";
    m.body = "See you at noon.";
    m.attachments = {{"menu.pdf", 100}};
    write_bytes(f.dir / "lunch.msg", fixtures::outlook_msg(m));
    write_bytes(f.dir / "broken.msg", fixtures::text("not a message"));
    f.start();
    f.on();
    f.select("lunch.msg");
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Text; }));
    const QString text = f.pane().text();
    CHECK(text.startsWith(QStringLiteral("From: Ann <ann@example.com>\nTo: Bob\nSubject: Lunch\n")));
    CHECK(text.contains(QStringLiteral("Attachments: menu.pdf (100 bytes)")));
    CHECK(text.endsWith(QStringLiteral("See you at noon.")));
    CHECK(f.pane().button(QStringLiteral("preview-wrap"))->isVisibleTo(&f.pane()));  // long lines can wrap

    f.select("broken.msg");
    REQUIRE(wait_for([&] { return f.pane().message().contains(QStringLiteral("Cannot read this Outlook message.")); }));
}

TEST_CASE("the text preview finds: every match marked, Enter and Shift+Enter step round, Escape closes",
          "[ui][qt][preview]") {
    Fixture f;
    write(f.dir / "a.txt", "Apple pie\nno fruit here\napple juice\nAPPLE tart\n");
    write(f.dir / "b.txt", "one apple only");
    f.start();
    f.on();
    f.select("a.txt");
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Text; }));
    QToolButton* find = f.pane().button(QStringLiteral("preview-find"));
    REQUIRE(find != nullptr);
    CHECK(find->isVisibleTo(&f.pane()));
    CHECK_FALSE(f.pane().find_open());
    find->click();
    REQUIRE(f.pane().find_open());
    QLineEdit* field = f.pane().find_field();
    REQUIRE(wait_for([&] { return field->hasFocus(); }));

    QTest::keyClicks(field, QStringLiteral("apple"));  // through the window's key filter, like typing
    CHECK(f.pane().find_matches() == 3);  // case does not matter
    CHECK(f.pane().find_current() == 1);
    CHECK(f.pane().selected_text() == QStringLiteral("Apple"));
    auto* count = f.pane().findChild<QLabel*>(QStringLiteral("preview-find-count"));
    CHECK(count->text() == QStringLiteral("1 of 3"));
    QTest::keyClick(field, Qt::Key_Return);
    CHECK(f.pane().find_current() == 2);
    CHECK(f.pane().selected_text() == QStringLiteral("apple"));
    QTest::keyClick(field, Qt::Key_Return);
    QTest::keyClick(field, Qt::Key_Return);  // round the end
    CHECK(f.pane().find_current() == 1);
    QTest::keyClick(field, Qt::Key_Return, Qt::ShiftModifier);  // and back round the start
    CHECK(f.pane().find_current() == 3);
    CHECK(f.pane().selected_text() == QStringLiteral("APPLE"));
    f.pane().button(QStringLiteral("preview-find-previous"))->click();
    CHECK(f.pane().find_current() == 2);

    QTest::keyClicks(field, QStringLiteral("x"));
    CHECK(f.pane().find_matches() == 0);
    CHECK(count->text() == QStringLiteral("No matches"));
    QTest::keyClick(field, Qt::Key_Backspace);
    CHECK(f.pane().find_matches() == 3);

    // another text file: the same term is looked for in it
    f.select("b.txt");
    REQUIRE(wait_for([&] { return f.pane().text() == QStringLiteral("one apple only"); }));
    CHECK(f.pane().find_open());
    CHECK(f.pane().find_matches() == 1);

    QTest::keyClick(field, Qt::Key_Escape);
    CHECK_FALSE(f.pane().find_open());
    CHECK_FALSE(find->isChecked());
    CHECK(f.pane().find_matches() == 0);
    CHECK(f.pane().content() == PreviewPane::Content::Text);  // Escape closed only the find bar

    find->click();
    CHECK(f.pane().find_matches() == 1);  // the term is kept
    f.pane().show_image(QImage(8, 8, QImage::Format_RGB32));
    CHECK_FALSE(f.pane().find_open());
    CHECK_FALSE(find->isVisibleTo(&f.pane()));
    f.pane().show_text(QStringLiteral("apple again"));  // on until closed: back with the next text
    CHECK(f.pane().find_open());
    CHECK(f.pane().find_matches() == 1);
}

namespace {

/// Headless 3D views (they stay without drawing: offscreen has no graphics API) while it lives; earlier failures
/// of the graphics card are forgotten, before and after.
struct Headless3d {
    explicit Headless3d(bool on) { ui::ModelView::set_headless_for_tests(on); }
    ~Headless3d() { ui::ModelView::set_headless_for_tests(false); }
};

}  // namespace

TEST_CASE("a 3MF model shows in the 3D view: drag turns it, the wheel zooms, right-drag pans, double-click fits",
          "[ui][qt][preview][3d]") {
    const Headless3d headless(true);
    Fixture f;
    fixtures::ThreeMfSpec model;
    model.boxes = {{10, 20, 30, 0, 0, 0}, {10, 10, 10, 40, 0, 0}};
    write_bytes(f.dir / "blocks.3mf", fixtures::threemf(model));
    write_bytes(f.dir / "a.txt", fixtures::text("text"));
    f.start();
    f.on();

    f.select("blocks.3mf");
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Model3d; }));
    ui::ModelView* view = f.pane().model_view();
    REQUIRE(view != nullptr);
    CHECK(view->scene_triangles() == 24);  // both blocks (drawing them needs a graphics card: checked by hand)
    CHECK(f.pane().info_summary() == QStringLiteral("2 objects · 50.0 × 20.0 × 30.0 mm"));
    CHECK(f.pane().image().isNull());  // no picture drawn on the processor
    CHECK_FALSE(ui::ModelView::gpu_failed());
    CHECK(view->focusPolicy() == Qt::NoFocus);  // the keys keep driving the list

    const orbit::Camera start = view->camera();
    const QPoint mid(view->width() / 2, view->height() / 2);
    const auto mouse = [&](QEvent::Type type, QPoint at, Qt::MouseButton button, Qt::MouseButtons held,
                           Qt::KeyboardModifiers mods = Qt::NoModifier) {
        QMouseEvent e(type, QPointF(at), QPointF(view->mapToGlobal(at)), button, held, mods);
        QApplication::sendEvent(view, &e);
    };
    // a drag with the left button turns it
    mouse(QEvent::MouseButtonPress, mid, Qt::LeftButton, Qt::LeftButton);
    mouse(QEvent::MouseMove, mid + QPoint(60, 25), Qt::NoButton, Qt::LeftButton);
    mouse(QEvent::MouseButtonRelease, mid + QPoint(60, 25), Qt::LeftButton, Qt::NoButton);
    CHECK(view->camera().yaw != start.yaw);
    CHECK(view->camera().pitch > start.pitch);
    CHECK(view->camera().target == start.target);

    // the wheel zooms (no Ctrl needed: nothing scrolls here)
    QWheelEvent wheel(QPointF(mid), QPointF(view->mapToGlobal(mid)), QPoint(), QPoint(0, 120), Qt::NoButton,
                      Qt::NoModifier, Qt::NoScrollPhase, false);
    QApplication::sendEvent(view, &wheel);
    CHECK(view->camera().zoom == Catch::Approx(pv::ZOOM_STEP));

    // a right drag pans, and so does Shift + left drag; turning stays as it was
    const double yaw = view->camera().yaw;
    mouse(QEvent::MouseButtonPress, mid, Qt::RightButton, Qt::RightButton);
    mouse(QEvent::MouseMove, mid + QPoint(40, 0), Qt::NoButton, Qt::RightButton);
    mouse(QEvent::MouseButtonRelease, mid + QPoint(40, 0), Qt::RightButton, Qt::NoButton);
    const orbit::Vec3 panned = view->camera().target;
    CHECK(panned != start.target);
    mouse(QEvent::MouseButtonPress, mid, Qt::LeftButton, Qt::LeftButton, Qt::ShiftModifier);
    mouse(QEvent::MouseMove, mid + QPoint(0, 40), Qt::NoButton, Qt::LeftButton, Qt::ShiftModifier);
    mouse(QEvent::MouseButtonRelease, mid + QPoint(0, 40), Qt::LeftButton, Qt::NoButton, Qt::ShiftModifier);
    CHECK(view->camera().target != panned);
    CHECK(view->camera().yaw == yaw);

    // a double-click shows it whole again
    mouse(QEvent::MouseButtonDblClick, mid, Qt::LeftButton, Qt::LeftButton);
    CHECK(view->camera().zoom == 1);
    CHECK(view->camera().yaw == Catch::Approx(start.yaw));
    CHECK(view->camera().target == start.target);

    // the tool buttons: zoom, fit, turn; nothing to save, no 100%
    f.pane().button(QStringLiteral("preview-zoom-in"))->click();
    CHECK(view->camera().zoom == Catch::Approx(pv::ZOOM_STEP));
    f.pane().button(QStringLiteral("preview-zoom-out"))->click();
    CHECK(view->camera().zoom == Catch::Approx(1));
    CHECK_FALSE(f.pane().button(QStringLiteral("preview-save"))->isEnabled());
    CHECK_FALSE(f.pane().button(QStringLiteral("preview-actual"))->isEnabled());

    // the 3D controls (asked for 2026-12-02): a row of their own, the picture's rotate buttons hidden
    REQUIRE(f.pane().model_tools()->isVisibleTo(&f.pane()));
    CHECK_FALSE(f.pane().button(QStringLiteral("preview-rotate-right"))->isVisibleTo(&f.pane()));
    const double deg = std::acos(-1.0) / 180;
    f.pane().button(QStringLiteral("preview-3d-turn-right"))->click();
    CHECK(view->camera().yaw == Catch::Approx(start.yaw - 15 * deg));
    f.pane().button(QStringLiteral("preview-3d-turn-left"))->click();
    CHECK(view->camera().yaw == Catch::Approx(start.yaw));
    f.pane().button(QStringLiteral("preview-3d-tilt-down"))->click();
    CHECK(view->camera().pitch == Catch::Approx(start.pitch + 15 * deg));
    f.pane().button(QStringLiteral("preview-3d-tilt-up"))->click();
    CHECK(view->camera().pitch == Catch::Approx(start.pitch));
    for (const char* id : {"preview-3d-pan-left", "preview-3d-pan-right", "preview-3d-pan-up", "preview-3d-pan-down"}) {
        const orbit::Vec3 before = view->camera().target;
        f.pane().button(QString::fromLatin1(id))->click();
        CHECK(view->camera().target != before);
    }
    CHECK(view->camera().target[0] == Catch::Approx(start.target[0]).margin(1e-9));  // left and right cancel out
    // the standard views, from the cube's menu
    QToolButton* views = f.pane().button(QStringLiteral("preview-3d-views"));
    REQUIRE(views->menu() != nullptr);
    const auto pick = [&](const QString& label) {
        for (QAction* a : views->menu()->actions()) {
            if (a->text() == label) {
                a->trigger();
                return true;
            }
        }
        return false;
    };
    REQUIRE(pick(QStringLiteral("Top")));
    CHECK(view->camera().pitch == Catch::Approx(orbit::MAX_PITCH_DEGREES * deg));
    CHECK(view->camera().target == orbit::Vec3{0, 0, 0});
    REQUIRE(pick(QStringLiteral("Right")));
    CHECK(view->camera().yaw == Catch::Approx(std::acos(-1.0) / 2));
    CHECK(view->camera().pitch == Catch::Approx(0).margin(1e-12));
    REQUIRE(pick(QStringLiteral("3D (the starting view)")));
    CHECK(view->camera().yaw == Catch::Approx(start.yaw));
    CHECK(view->camera().pitch == Catch::Approx(start.pitch));
    f.pane().button(QStringLiteral("preview-3d-turn-right"))->click();
    f.pane().button(QStringLiteral("preview-fit"))->click();  // Fit is the starting view too
    CHECK(view->camera().yaw == Catch::Approx(start.yaw));

    // another file lets the model go (its buffers on the card too), and the 3D controls
    f.select("a.txt");
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Text; }));
    CHECK_FALSE(view->has_scene());
    CHECK_FALSE(f.pane().model_tools()->isVisibleTo(&f.pane()));
}

// The offscreen platform has no graphics card (QRhi is not supported there): the 3D view fails and the preview
// draws the model as a shaded picture instead, as on a computer without a usable driver.
TEST_CASE("a 3MF model previews as a shaded picture with its facts when the 3D view can't draw; else its own "
          "thumbnail; a damaged one says why",
          "[ui][qt][preview]") {
    const Headless3d headless(false);
    Fixture f;
    fixtures::ThreeMfSpec model;
    model.boxes = {{10, 20, 30, 0, 0, 0}, {10, 10, 10, 40, 0, 0}};
    model.title = "Two blocks";
    write_bytes(f.dir / "blocks.3mf", fixtures::threemf(model));
    fixtures::ThreeMfSpec only_thumb;
    only_thumb.model_override = "<model><resources/></model>";
    only_thumb.thumbnail = fixtures::png(64, 48, 200, 10, 10);
    write_bytes(f.dir / "thumb.3mf", fixtures::threemf(only_thumb));
    write_bytes(f.dir / "broken.3mf", fixtures::text("not a zip"));
    f.start();
    f.on();

    f.select("blocks.3mf");
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Image; }));
    CHECK(ui::ModelView::gpu_failed());
    const QImage& img = f.pane().image();
    CHECK(std::max(img.width(), img.height()) == pv::MODEL_SIDE);
    CHECK(qAlpha(img.pixel(0, 0)) == 0);  // a clear background
    // it says why it can't be turned
    CHECK(f.pane().info_summary() == QStringLiteral("2 objects · 50.0 × 20.0 × 30.0 mm · picture only (no 3D graphics)"));
    bool titled = false;
    for (const auto& [label, value] : f.pane().info_rows()) {
        titled = titled || (label == QStringLiteral("Title") && value == QStringLiteral("Two blocks"));
    }
    CHECK(titled);
    CHECK_FALSE(f.pane().button(QStringLiteral("preview-save"))->isEnabled());
    f.pane().button(QStringLiteral("preview-rotate-right"))->click();  // the view turns like a picture
    CHECK(f.pane().rotation() == 1);

    f.select("thumb.3mf");
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Image && f.pane().image().width() == 64; }));
    CHECK(f.pane().image().height() == 48);
    CHECK(f.pane().info_summary() == QStringLiteral("The file's own preview picture"));

    f.select("broken.3mf");
    REQUIRE(wait_for([&] { return f.pane().message().contains(QStringLiteral("not a readable ZIP package")); }));
}

// Needs a graphics card and a display, so it is hidden and run by hand:
//   FILEEM_TEST_QPA=xcb build/<preset>/tests/unit/fileem_unit_tests "[.gpu]"
// (FILEEM_GPU_SHOT=<file.png> keeps the frame). The shaders, the clip-space correction and the upload are only
// exercised here: the offscreen platform the other tests use has no graphics API.
TEST_CASE("the 3D view draws the model on a real graphics card", "[.gpu]") {
    testing::qt_app();
    fixtures::ThreeMfSpec spec;
    spec.boxes = {{20, 20, 20, 0, 0, 0}};
    const auto m = model3mf::read([parts = fixtures::threemf_parts(spec)](const std::string& name)
                                      -> std::optional<std::vector<std::uint8_t>> {
        for (const auto& [n, bytes] : parts) {
            if (n == name) {
                return bytes;
            }
        }
        return std::nullopt;
    });
    REQUIRE(m);
    ui::ModelView view;
    view.resize(400, 300);
    view.set_scene(std::make_shared<model3mf::Scene>(model3mf::bake(*m)));
    view.show();
    REQUIRE(wait_for([&] { return view.frames() > 0 || ui::ModelView::gpu_failed(); }));
    REQUIRE_FALSE(ui::ModelView::gpu_failed());
    const QImage shot = view.grab_frame();
    REQUIRE_FALSE(shot.isNull());
    if (const QString keep = qEnvironmentVariable("FILEEM_GPU_SHOT"); !keep.isEmpty()) {
        shot.save(keep);
    }
    CHECK(view.drawn_triangles() == 12);
    const QColor bg = view.palette().color(QPalette::Base);
    const QColor corner = shot.pixelColor(2, 2);
    const QColor middle = shot.pixelColor(shot.width() / 2, shot.height() / 2);
    CHECK(corner.rgb() == bg.rgb());
    CHECK(middle.rgb() != bg.rgb());  // the cube covers the middle
    CHECK(middle.blue() > middle.red());  // in the model's blue-grey
    // three faces in sight, in different light: more than one shade of the colour
    QSet<QRgb> shades;
    for (int y = 0; y < shot.height(); y += 4) {
        for (int x = 0; x < shot.width(); x += 4) {
            const QRgb px = shot.pixel(x, y);
            if (px != bg.rgb()) {
                shades.insert(px);
            }
        }
    }
    CHECK(shades.size() >= 3);
    // turned a quarter, it still covers the middle
    view.turn(90);
    const QImage turned = view.grab_frame();
    CHECK(turned.pixelColor(turned.width() / 2, turned.height() / 2).rgb() != bg.rgb());
}

namespace {
/// Counts the native surfaces a window loses (a window Qt destroys and makes again vanishes from the screen).
struct SurfaceCounter : QObject {
    int destroyed = 0;
    bool eventFilter(QObject*, QEvent* e) override {
        if (e->type() == QEvent::PlatformSurface && static_cast<QPlatformSurfaceEvent*>(e)->surfaceEventType() ==
                                                        QPlatformSurfaceEvent::SurfaceAboutToBeDestroyed) {
            ++destroyed;
        }
        return false;
    }
};
}  // namespace

// Also by hand (see above). The view draws in a native child window of its own: as a QRhiWidget, Qt destroyed and
// made again the whole window it was added to (the main window vanished and came back when a model was picked with
// the preview docked), and one constructed in a shown window got no QRhi at all.
TEST_CASE("the preview's 3D view draws in its own child window: the app's windows are never made again",
          "[.gpu]") {
    Fixture f;
    ui::ModelView::set_headless_for_tests(false);  // forgets earlier failures; the real graphics card
    fixtures::ThreeMfSpec model;
    model.boxes = {{10, 20, 30, 0, 0, 0}};
    write_bytes(f.dir / "block.3mf", fixtures::threemf(model));
    write_bytes(f.dir / "a.txt", fixtures::text("text"));
    f.start();
    f.on();
    f.preview().set_docked(true);
    f.wait_idle();
    SurfaceCounter main_window, preview_window;
    f.window->windowHandle()->installEventFilter(&main_window);
    if (QWindow* w = f.preview().windowHandle()) {
        w->installEventFilter(&preview_window);
    }

    f.select("block.3mf");
    REQUIRE(wait_for([&] {
        return f.pane().content() == PreviewPane::Content::Model3d && f.pane().model_view()->frames() > 0;
    }));
    ui::ModelView* view = f.pane().model_view();
    CHECK_FALSE(ui::ModelView::gpu_failed());
    CHECK(view->drawn_triangles() == 12);
    CHECK(main_window.destroyed == 0);

    // a drag on the child window turns the model; a click there leaves the keys with the list
    QWindow* surface = view->surface_window();
    REQUIRE(surface != nullptr);
    QWidget* focused = QApplication::focusWidget();
    const double yaw = view->camera().yaw;
    const QPoint mid(surface->width() / 2, surface->height() / 2);
    QTest::mousePress(surface, Qt::LeftButton, {}, mid);
    QMouseEvent move(QEvent::MouseMove, QPointF(mid + QPoint(50, 0)), QPointF(surface->mapToGlobal(mid + QPoint(50, 0))),
                     Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
    QCoreApplication::sendEvent(surface, &move);
    QTest::mouseRelease(surface, Qt::LeftButton, {}, mid + QPoint(50, 0));
    CHECK(view->camera().yaw != yaw);
    QCoreApplication::processEvents();
    CHECK(QApplication::focusWidget() == focused);

    // floating and docked again: drawn each time, and still no window made again
    for (const bool dock : {false, true}) {
        INFO("docked " << dock);
        const int before = view->frames();
        f.preview().set_docked(dock);
        view->turn(20);
        CHECK(wait_for([&] { return view->frames() > before || ui::ModelView::gpu_failed(); }));
        CHECK_FALSE(ui::ModelView::gpu_failed());
        CHECK(f.pane().content() == PreviewPane::Content::Model3d);
    }
    // and away to a text file and back
    f.select("a.txt");
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Text; }));
    f.select("block.3mf");
    const int before = view->frames();
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Model3d && view->frames() > before; }));
    CHECK(main_window.destroyed == 0);
    CHECK(preview_window.destroyed == 0);
}

// ---- the rest of a long text, read after its start ----

namespace {

/// Lines of text, `needle` in every 1000th, up to `bytes` (cut at a line end); `crlf` ends them with "\r\n".
std::string long_text(std::size_t bytes, bool crlf = false) {
    std::string text;
    for (int line = 0; text.size() < bytes; ++line) {
        text += "line " + std::to_string(line) + (line % 1000 == 0 ? " needle" : "") + " of the long text \xC3\xA9";
        text += crlf ? "\r\n" : "\n";
    }
    return text;
}

struct WholeTextLimits {
    WholeTextLimits(std::size_t piece, std::size_t whole) {
        ui::PreviewWindow::set_whole_text_limits_for_tests(piece, whole);
    }
    ~WholeTextLimits() {
        ui::PreviewWindow::set_whole_text_limits_for_tests(0, 0);
        ui::PreviewWindow::hold_pieces_for_tests(false);
    }
};

}  // namespace

TEST_CASE("a long text shows its start, then the rest piece by piece while the view stays put",
          "[ui][qt][preview][whole-text]") {
    Fixture f;
    const WholeTextLimits limits(100 * 1024, 0);  // several pieces after the first 256 KB
    ui::PreviewWindow::hold_pieces_for_tests(true);
    const std::string content = long_text(700 * 1024);
    write(f.dir / "long.txt", content);
    f.start();
    f.on();
    QToolButton* edit = f.pane().button(QStringLiteral("preview-edit"));

    f.select("long.txt");
    REQUIRE(wait_for([&] { return f.pane().text().startsWith(QStringLiteral("line 0")); }));
    const QString reading = QString::fromStdString(pv::reading_note());
    CHECK(f.pane().text().endsWith(reading));  // it says the rest is coming
    CHECK_FALSE(edit->isEnabled());
    CHECK(edit->toolTip().contains(QStringLiteral("still being read")));

    // the find bar on a term, the reader somewhere in the text, before the rest comes
    f.pane().button(QStringLiteral("preview-find"))->click();
    QTest::keyClicks(f.pane().find_field(), QStringLiteral("needle"));
    const int before = f.pane().find_matches();
    CHECK(before > 0);
    QTest::keyClick(f.pane().find_field(), Qt::Key_Return);
    const int current = f.pane().find_current();
    CHECK(current == 2);
    auto* text = f.pane().findChild<QPlainTextEdit*>(QStringLiteral("preview-text"));
    const int scrolled = text->verticalScrollBar()->value();
    CHECK(scrolled > 0);
    const QString selected = f.pane().selected_text();

    ui::PreviewWindow::hold_pieces_for_tests(false);
    f.preview().resume_pieces_for_tests();
    REQUIRE(wait_for([&] { return f.pane().text() == QString::fromStdString(content); }, 20000));
    // every piece, nothing twice, the note gone; the view as it was
    CHECK(text->verticalScrollBar()->value() == scrolled);
    CHECK(f.pane().selected_text() == selected);
    CHECK(f.pane().find_current() == current);
    CHECK(f.pane().find_matches() > before);  // the needles of the rest
    CHECK(edit->isEnabled());                 // now the whole file is here
    CHECK_FALSE(text->document()->isUndoAvailable());

    // the quick edit saves the whole file
    edit->click();
    text->moveCursor(QTextCursor::Start);
    text->insertPlainText(QStringLiteral("top\n"));
    f.pane().button(QStringLiteral("preview-text-save"))->click();
    REQUIRE(wait_for([&] { return !f.pane().editing(); }));
    CHECK(read_all(f.dir / "long.txt") == "top\n" + content);
}

TEST_CASE("another file drops the rest of a long text still being read", "[ui][qt][preview][whole-text]") {
    Fixture f;
    const WholeTextLimits limits(64 * 1024, 0);
    ui::PreviewWindow::hold_pieces_for_tests(true);
    write(f.dir / "long.txt", long_text(500 * 1024));
    write(f.dir / "short.txt", "short\n");
    f.start();
    f.on();
    f.select("long.txt");
    REQUIRE(wait_for([&] { return f.pane().text().startsWith(QStringLiteral("line 0")); }));
    f.select("short.txt");
    REQUIRE(wait_for([&] { return f.pane().text() == QStringLiteral("short\n"); }));
    ui::PreviewWindow::hold_pieces_for_tests(false);
    f.preview().resume_pieces_for_tests();  // the long file's next piece: not for what shows now
    for (int i = 0; i < 10; ++i) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    }
    CHECK(f.pane().text() == QStringLiteral("short\n"));
}

TEST_CASE("a long text stops at the whole file's limit and says so; Latin-1 and CRLF read on as they began",
          "[ui][qt][preview][whole-text]") {
    Fixture f;
    const WholeTextLimits limits(64 * 1024, 400 * 1024);
    const std::string huge = long_text(900 * 1024);
    write(f.dir / "huge.txt", huge);
    // Latin-1 (the é as one byte) with "\r\n" lines, one of them split by the first 256 KB
    std::string latin;
    for (const char c : long_text(300 * 1024, true)) {
        if (static_cast<unsigned char>(c) == 0xC3) {
            continue;
        }
        latin += static_cast<unsigned char>(c) == 0xA9 ? '\xE9' : c;
    }
    const std::size_t cut = preview::MAX_TEXT_BYTES;
    while (latin[cut - 1] != '\r') {  // push the line ends along until one is split by the cut
        latin.insert(latin.begin() + static_cast<std::ptrdiff_t>(latin.find('\r', cut - 200)), 'x');
    }
    REQUIRE(latin.substr(cut - 1, 2) == "\r\n");
    write(f.dir / "latin.txt", latin);
    f.start();
    f.on();
    QToolButton* edit = f.pane().button(QStringLiteral("preview-edit"));

    f.select("huge.txt");
    const QString limit_note = QString::fromStdString(pv::truncated_note(400 * 1024));
    CHECK(limit_note.contains(QStringLiteral("400 KB")));
    REQUIRE(wait_for([&] { return f.pane().text().endsWith(limit_note); }, 20000));
    const QString body = f.pane().text().chopped(limit_note.size());
    CHECK(QString::fromStdString(huge).startsWith(body));
    CHECK(body.toUtf8().size() <= 400 * 1024);
    CHECK(body.toUtf8().size() > 390 * 1024);
    CHECK_FALSE(edit->isEnabled());  // not the whole file

    f.select("latin.txt");
    QString expected = QString::fromLatin1(latin.data(), static_cast<qsizetype>(latin.size()));
    expected.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));  // one line end each, also the split one
    REQUIRE(wait_for([&] { return f.pane().text() == expected; }, 20000));
    CHECK(edit->isEnabled());
}

// Asked for 2026-12-07: JSON, XML, YAML and .properties are checked as they show and while they are
// edited; the check bar names the first problem, links to it and marks its line.
TEST_CASE("JSON, XML, YAML and properties files are checked, live while editing", "[ui][qt][preview][check]") {
    Fixture f;
    write(f.dir / "good.json", "{\"a\": 1}\n");
    write(f.dir / "bad.json", "{\n  \"a\": 1,\n}\n");
    write(f.dir / "bad.yaml", "a: 1\n b: 2\n");
    write(f.dir / "dup.properties", "a=1\na=2\n");
    write(f.dir / "good.xml", "<a><b/></a>\n");
    write(f.dir / "notes.txt", "{ not checked\n");
    f.start();
    f.on();
    const auto show = [&](const char* name) {  // waits for that file's own text and its check
        const QString content = QString::fromStdString(read_all(f.dir / name));
        f.select(name);
        REQUIRE(wait_for([&] { return f.pane().text() == content && f.pane().checked(); }));
    };
    show("good.json");
    CHECK(f.pane().check_text() == QStringLiteral("✓ Valid JSON"));
    CHECK(f.pane().button(QStringLiteral("preview-format"))->isVisibleTo(&f.pane()));
    show("good.xml");
    CHECK(f.pane().check_text() == QStringLiteral("✓ Valid XML"));
    show("bad.yaml");
    CHECK(f.pane().check_text().startsWith(QStringLiteral("Line 2, column ")));
    show("dup.properties");
    CHECK(f.pane().check_text() ==
          QStringLiteral("Line 2, column 1: The key \"a\" is given twice (first on line 1); the later value wins"));

    show("bad.json");
    CHECK(f.pane().check_text() == QStringLiteral("Line 2, column 9: A comma before '}' is not allowed"));
    auto* text = f.pane().findChild<QPlainTextEdit*>(QStringLiteral("preview-text"));
    // its line is marked, and the link puts the cursor on the problem
    const auto marked_line = [&] {
        for (const QTextEdit::ExtraSelection& s : text->extraSelections()) {
            if (s.format.property(QTextFormat::FullWidthSelection).toBool()) {
                return s.cursor.blockNumber() + 1;
            }
        }
        return 0;
    };
    CHECK(marked_line() == 2);
    f.pane().go_to_problem();
    CHECK(text->textCursor().blockNumber() == 1);
    CHECK(text->textCursor().positionInBlock() == 8);

    // live while editing: fixed, then broken again
    f.pane().button(QStringLiteral("preview-edit"))->click();
    REQUIRE(f.pane().editing());
    QTextCursor c(text->document()->findBlockByNumber(1));
    c.movePosition(QTextCursor::EndOfBlock);
    c.deletePreviousChar();  // the comma
    REQUIRE(wait_for([&] { return f.pane().checked() && f.pane().check_text() == QStringLiteral("✓ Valid JSON"); }));
    CHECK(marked_line() == 0);
    c.insertText(QStringLiteral(" x"));
    REQUIRE(wait_for([&] { return f.pane().checked() && f.pane().check_problem().has_value(); }));
    CHECK(f.pane().check_text().startsWith(QStringLiteral("Line 2, column 10: ")));
    f.pane().discard_edit();

    // a file that isn't one of them has neither the bar nor the button
    show("good.json");
    f.select("notes.txt");
    REQUIRE(wait_for([&] { return f.pane().text().startsWith(QStringLiteral("{ not")); }));
    CHECK(f.pane().check_text().isEmpty());
    CHECK_FALSE(f.pane().button(QStringLiteral("preview-format"))->isVisibleTo(&f.pane()));
}

// Asked for 2026-12-07: formatting for a look (the file stays), formatting saved to the file, and
// formatting the text being edited.
TEST_CASE("formatting shows a formatted view, saves the formatted file, or formats the edit",
          "[ui][qt][preview][check][edit]") {
    Fixture f;
    write(f.dir / "a.json", "{\"a\":[1,2],\"b\":{}}\r\n");
    write(f.dir / "bad.json", "[1,]\n");
    f.start();
    f.on();
    f.select("a.json");
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Text && f.pane().checked(); }));
    const auto act = [&](const char* id) {
        QAction* a = f.pane().format_menu()->findChild<QAction*>(QString::fromLatin1(id));
        REQUIRE(a != nullptr);
        REQUIRE(a->isEnabled());
        a->trigger();
    };
    const QString formatted = QStringLiteral("{\n  \"a\": [\n    1,\n    2\n  ],\n  \"b\": {}\n}\n");

    // the formatted view: the file stays as it was
    act("format-view");
    REQUIRE(wait_for([&] { return f.pane().formatted_view(); }));
    CHECK(f.pane().text() == formatted);
    CHECK(f.pane().check_text().endsWith(QStringLiteral("Formatted view: the file is unchanged")));
    CHECK(read_all(f.dir / "a.json") == "{\"a\":[1,2],\"b\":{}}\r\n");
    CHECK(f.pane().format_menu()->findChild<QAction*>(QStringLiteral("format-view"))->isChecked());
    act("format-view");  // again: the file's own text
    CHECK_FALSE(f.pane().formatted_view());
    CHECK(f.pane().text() == QStringLiteral("{\"a\":[1,2],\"b\":{}}\n"));

    // format and save: the file is formatted, its \r\n line ends kept
    act("format-save");
    REQUIRE(wait_for([&] { return read_all(f.dir / "a.json") != "{\"a\":[1,2],\"b\":{}}\r\n" && !f.pane().editing(); }));
    QString expected = formatted;
    expected.replace(QStringLiteral("\n"), QStringLiteral("\r\n"));
    CHECK(read_all(f.dir / "a.json") == expected.toStdString());
    CHECK(f.pane().text() == formatted);
    // formatted already
    act("format-view");
    REQUIRE(wait_for([&] { return f.pane().check_text().endsWith(QStringLiteral("Already formatted")); }));
    CHECK_FALSE(f.pane().formatted_view());

    // while editing: the edit is formatted, Ctrl+Z undoes it, nothing is saved until Save
    f.pane().button(QStringLiteral("preview-edit"))->click();
    REQUIRE(f.pane().editing());
    auto* text = f.pane().findChild<QPlainTextEdit*>(QStringLiteral("preview-text"));
    {
        QTextCursor c(text->document());
        c.select(QTextCursor::Document);
        c.insertText(QStringLiteral("[3,4]"));
    }
    CHECK(f.pane().format_menu()->findChild<QAction*>(QStringLiteral("format-save")) == nullptr);
    act("format-edit");
    REQUIRE(wait_for([&] { return f.pane().text() == QStringLiteral("[\n  3,\n  4\n]"); }));
    text->undo();
    CHECK(f.pane().text() == QStringLiteral("[3,4]"));
    CHECK(read_all(f.dir / "a.json") == expected.toStdString());
    f.pane().discard_edit();

    // a file that isn't valid is left as it is, with the reason
    f.select("bad.json");
    REQUIRE(wait_for([&] { return f.pane().text() == QStringLiteral("[1,]\n") && f.pane().checked(); }));
    act("format-save");
    REQUIRE(wait_for([&] { return f.pane().check_text().contains(QStringLiteral("Not formatted: ")); }));
    CHECK(f.pane().check_text().endsWith(QStringLiteral("Not formatted: A comma before ']' is not allowed")));
    CHECK_FALSE(f.pane().editing());
    CHECK(read_all(f.dir / "bad.json") == "[1,]\n");

    // not while the line filter hides lines
    f.pane().set_line_filter_open(true);
    f.pane().set_line_filter(QStringLiteral("1"));
    CHECK_FALSE(f.pane().button(QStringLiteral("preview-format"))->isEnabled());
}

// Asked for 2026-12-08: Tab goes round the tree and the files from the docked preview too; an edit keeps
// Tab for indenting, and a field being typed into keeps it.
TEST_CASE("Tab moves between the tree and the files from the docked preview, not while editing",
          "[ui][qt][preview][edit][dual]") {
    Fixture f;
    write(f.dir / "a.txt", "one\n");
    f.start();
    f.on();
    f.preview().set_docked(true);
    f.select("a.txt");
    REQUIRE(wait_for([&] { return f.pane().text() == QStringLiteral("one\n"); }));
    auto* text = f.pane().findChild<QPlainTextEdit*>(QStringLiteral("preview-text"));
    REQUIRE(text->window() == f.window.get());  // docked: in the main window
    f.window->activateWindow();
    REQUIRE(wait_for([&] { return QApplication::activeWindow() == f.window.get(); }));
    text->setFocus(Qt::OtherFocusReason);
    REQUIRE(wait_for([&] { return text->hasFocus(); }));
    f.key(Qt::Key_Tab, f.window.get());
    CHECK(QApplication::focusWidget() == &f.window->left().tree());  // round the stops: the tree comes next
    f.key(Qt::Key_Tab, f.window.get());
    CHECK(f.tab()->is_list_widget(QApplication::focusWidget()));
    text->setFocus(Qt::OtherFocusReason);
    REQUIRE(wait_for([&] { return text->hasFocus(); }));
    f.key(Qt::Key_Backtab, f.window.get(), Qt::ShiftModifier);
    CHECK(QApplication::focusWidget() == &f.window->left().tree());  // back from the files: the tree
    CHECK_FALSE(text->hasFocus());

    // editing: Tab indents and the focus stays
    f.pane().button(QStringLiteral("preview-edit"))->click();
    REQUIRE(f.pane().editing());
    text->setFocus(Qt::OtherFocusReason);
    REQUIRE(wait_for([&] { return text->hasFocus(); }));
    text->moveCursor(QTextCursor::Start);
    f.key(Qt::Key_Tab, f.window.get());
    CHECK(text->hasFocus());
    CHECK(text->toPlainText() == QStringLiteral("\tone\n"));
    f.pane().button(QStringLiteral("preview-edit-cancel"))->click();

    // the filter box is typed into: Tab is its own
    QLineEdit* filter = f.tab()->filter();
    REQUIRE(filter->isVisible());
    filter->setFocus(Qt::OtherFocusReason);
    REQUIRE(wait_for([&] { return filter->hasFocus(); }));
    f.key(Qt::Key_Tab, f.window.get());
    CHECK(QApplication::focusWidget() != &f.window->left().tree());
    f.preview().set_docked(false);
}

// Asked for 2026-12-07: while editing, Tab and Shift+Tab indent in the file's own way instead of moving
// the focus; outside an edit Tab still moves it.
TEST_CASE("Tab and Shift+Tab indent the edited text in the file's own indentation", "[ui][qt][preview][edit]") {
    Fixture f;
    write(f.dir / "a.txt", "one\n    two\nthree\n");  // indented by 4 spaces
    write(f.dir / "tabs.txt", "plain\nlines\n");    // nothing indented: a tab
    f.start();
    f.on();
    f.select("a.txt");
    REQUIRE(wait_for([&] { return f.pane().text() == QStringLiteral("one\n    two\nthree\n"); }));
    auto* text = f.pane().findChild<QPlainTextEdit*>(QStringLiteral("preview-text"));
    const auto key = [&](Qt::Key k, Qt::KeyboardModifiers mods = Qt::NoModifier) {
        QTest::keyClick(text->window()->windowHandle(), k, mods);  // through the window, like typing
        QCoreApplication::processEvents();
    };

    // not editing: Tab moves the focus and changes nothing
    text->setFocus(Qt::OtherFocusReason);
    text->window()->activateWindow();
    REQUIRE(wait_for([&] { return text->hasFocus(); }));
    key(Qt::Key_Tab);
    CHECK(f.pane().text() == QStringLiteral("one\n    two\nthree\n"));

    f.pane().button(QStringLiteral("preview-edit"))->click();
    REQUIRE(f.pane().editing());
    REQUIRE(wait_for([&] { return text->hasFocus(); }));
    // at the cursor: to the next stop of 4
    QTextCursor c(text->document());
    c.setPosition(1);  // "o|ne"
    text->setTextCursor(c);
    key(Qt::Key_Tab);
    CHECK(f.pane().text() == QStringLiteral("o   ne\n    two\nthree\n"));
    CHECK(text->hasFocus());
    text->undo();
    // the selected lines: each one step in, then out again; one undo step each
    c.setPosition(0);
    c.setPosition(text->document()->findBlockByNumber(2).position() + 2, QTextCursor::KeepAnchor);
    text->setTextCursor(c);
    key(Qt::Key_Tab);
    CHECK(f.pane().text() == QStringLiteral("    one\n        two\n    three\n"));
    key(Qt::Key_Backtab, Qt::ShiftModifier);
    key(Qt::Key_Backtab, Qt::ShiftModifier);
    CHECK(f.pane().text() == QStringLiteral("one\ntwo\nthree\n"));
    text->undo();
    CHECK(f.pane().text() == QStringLiteral("one\n    two\nthree\n"));
    text->undo();
    CHECK(f.pane().text() == QStringLiteral("    one\n        two\n    three\n"));
    text->undo();
    CHECK(f.pane().text() == QStringLiteral("one\n    two\nthree\n"));
    // Shift+Tab on the cursor's line, wherever the cursor is in it
    c = QTextCursor(text->document()->findBlockByNumber(1));
    c.movePosition(QTextCursor::EndOfBlock);
    text->setTextCursor(c);
    key(Qt::Key_Backtab, Qt::ShiftModifier);
    CHECK(f.pane().text() == QStringLiteral("one\ntwo\nthree\n"));
    CHECK(text->textCursor().positionInBlock() == 3);
    f.pane().discard_edit();

    // a file with nothing indented gets a tab
    f.select("tabs.txt");
    REQUIRE(wait_for([&] { return f.pane().text() == QStringLiteral("plain\nlines\n"); }));
    f.pane().button(QStringLiteral("preview-edit"))->click();
    REQUIRE(f.pane().editing());
    text->moveCursor(QTextCursor::Start);
    key(Qt::Key_Tab);
    CHECK(f.pane().text() == QStringLiteral("\tplain\nlines\n"));
    f.pane().discard_edit();
}

// ---- asked for 2026-12-22 ----

namespace {

fixtures::Bytes test_data(const std::string& name) {
    std::ifstream in(fs::path(FILEEM_TEST_DATA) / name, std::ios::binary);
    REQUIRE(in);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

/// The "Show as" menu's entry for `view`, freshly made as a click on the button does.
QAction* view_action(PreviewPane& pane, preview::ViewAs view) {
    for (QAction* a : pane.view_as_menu()->actions()) {
        if (a->text() == QString::fromLatin1(preview::view_name(view))) {
            return a;
        }
    }
    return nullptr;
}

QPushButton* button(QWidget& in, const char* name) {
    auto* b = in.findChild<QPushButton*>(QString::fromLatin1(name));
    REQUIRE(b != nullptr);
    return b;
}

}  // namespace

TEST_CASE("a compiled Java class shows as Java source, and raw when asked for", "[ui][qt][preview][java]") {
    Fixture f;
    write_bytes(f.dir / "Pair.class", test_data("java/Pair.class"));
    write(f.dir / "Broken.class", std::string("\xca\xfe\xba\xbe\0\0\0\x34\0\x10", 10));
    f.start();
    f.on();
    f.select("Pair.class");
    REQUIRE(wait_for([&] { return f.pane().text().contains(QStringLiteral("public record Pair(String left, int right)")); }));
    CHECK(f.pane().content() == PreviewPane::Content::Text);

    QAction* raw = view_action(f.pane(), preview::ViewAs::Raw);
    REQUIRE(raw != nullptr);
    raw->trigger();
    REQUIRE(wait_for([&] { return f.pane().text().startsWith(QStringLiteral("00000000  ca fe ba be")); }));
    QAction* java = view_action(f.pane(), preview::ViewAs::Java);
    REQUIRE(java != nullptr);
    java->trigger();
    REQUIRE(wait_for([&] { return f.pane().text().contains(QStringLiteral("public record Pair")); }));

    // a damaged one says why, and can still be looked at
    f.select("Broken.class");
    REQUIRE(f.settled());
    REQUIRE(f.pane().content() == PreviewPane::Content::Message);
    CHECK(button(f.pane(), "preview-as-raw")->isVisible());
}

TEST_CASE("a file without a preview offers itself as text or raw", "[ui][qt][preview][showas]") {
    Fixture f;
    write(f.dir / "a.bin", std::string("ab\0\1\2cd", 7));
    write(f.dir / "b.bin", std::string("\0\1\2\3", 4));
    write(f.dir / "empty.bin", "");
    fs::create_directories(f.dir / "sub");
    f.start();
    f.on();
    f.select("a.bin");
    REQUIRE(f.settled());
    REQUIRE(f.pane().content() == PreviewPane::Content::Message);
    QPushButton* as_text = button(f.pane(), "preview-as-text");
    QPushButton* as_raw = button(f.pane(), "preview-as-raw");
    REQUIRE(as_text->isVisible());
    REQUIRE(as_raw->isVisible());
    as_raw->click();
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Text; }));
    CHECK(f.pane().text().startsWith(QStringLiteral("00000000  61 62 00 01 02 63 64")));

    // another file starts with what its own name and content say
    f.select("b.bin");
    REQUIRE(f.settled());
    CHECK(f.pane().content() == PreviewPane::Content::Message);
    CHECK(f.pane().view_as() == preview::ViewAs::Auto);
    f.select("a.bin");
    REQUIRE(f.settled());
    REQUIRE(f.pane().content() == PreviewPane::Content::Message);
    as_text->click();
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Text; }));
    CHECK(f.pane().text().startsWith(QStringLiteral("ab")));
    CHECK(f.pane().text().endsWith(QStringLiteral("cd")));

    // nothing to read in an empty file or a folder: no buttons
    for (const char* name : {"empty.bin", "sub"}) {
        INFO(name);
        f.select(name);
        REQUIRE(f.settled());
        CHECK_FALSE(as_text->isVisible());
    }
}

TEST_CASE("Show as changes how a text file is shown and names the choice", "[ui][qt][preview][showas]") {
    Fixture f;
    write(f.dir / "settings.txt", "# Title\n\n**bold**\n");
    write_bytes(f.dir / "dot.png", png(3, 2));
    f.start();
    f.on();
    f.select("settings.txt");
    REQUIRE(f.settled());
    auto* show_as = f.pane().findChild<QToolButton*>(QStringLiteral("preview-show-as"));
    REQUIRE(show_as != nullptr);
    CHECK(show_as->isVisible());
    CHECK(show_as->isEnabled());
    CHECK(view_action(f.pane(), preview::ViewAs::Auto)->isChecked());
    CHECK(view_action(f.pane(), preview::ViewAs::Java) == nullptr);  // only for a compiled class

    view_action(f.pane(), preview::ViewAs::Markdown)->trigger();
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Markdown; }));
    CHECK(view_action(f.pane(), preview::ViewAs::Markdown)->isChecked());
    CHECK_FALSE(view_action(f.pane(), preview::ViewAs::Auto)->isChecked());

    view_action(f.pane(), preview::ViewAs::Auto)->trigger();
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Text; }));
    CHECK(f.pane().text().startsWith(QStringLiteral("# Title")));

    // a picture has no text to show another way
    f.select("dot.png");
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Image; }));
    CHECK_FALSE(show_as->isVisible());
}

TEST_CASE("a certificate written as bare Base64 and a UTF-16 web page have a preview", "[ui][qt][preview]") {
    Fixture f;
    write_bytes(f.dir / "server.cer", test_data("x509/bare-base64.cer"));
    write(f.dir / "page.aspx", std::string("\xff\xfe<\0p\0>\0h\0i\0", 12));
    f.start();
    f.on();
    f.select("server.cer");
    REQUIRE(wait_for([&] { return f.pane().markdown_text().contains(QStringLiteral("test.example")); }));
    f.select("page.aspx");
    REQUIRE(wait_for([&] { return f.pane().text() == QStringLiteral("<p>hi"); }));
}

TEST_CASE("STL and OBJ models show in the 3D view", "[ui][qt][preview][3d]") {
    const Headless3d headless(true);
    Fixture f;
    write(f.dir / "one.stl", "solid a\nfacet normal 0 0 1\nouter loop\nvertex 0 0 0\nvertex 4 0 0\nvertex 0 5 0\n"
                             "endloop\nendfacet\nendsolid a\n");
    write(f.dir / "two.obj", "v 0 0 0\nv 1 0 0\nv 1 1 0\nv 0 1 0\nf 1 2 3 4\n");
    write(f.dir / "bad.stl", "solid a\nendsolid a\n");
    f.start();
    f.on();
    f.select("one.stl");
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Model3d; }));
    CHECK(f.pane().model_view()->scene_triangles() == 1);
    f.select("two.obj");
    REQUIRE(wait_for([&] {
        return f.pane().content() == PreviewPane::Content::Model3d && f.pane().model_view()->scene_triangles() == 2;
    }));
    f.select("bad.stl");
    REQUIRE(f.settled());
    CHECK(f.pane().content() == PreviewPane::Content::Message);
    CHECK(button(f.pane(), "preview-as-text")->isVisible());
}

TEST_CASE("an archive's sizes and dates stand in columns, right-aligned under their headers", "[ui][qt][preview][listing]") {
    Fixture f;
    write_bytes(f.dir / "pack.zip", fixtures::zip_store({{"a.txt", fixtures::text("hello")},
                                                        {"docs/long.txt", fixtures::text(std::string(5000, 'x'))}}));
    f.start();
    f.on();
    f.select("pack.zip");
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Archive; }));
    QTreeWidget* tree = f.pane().archive_view()->tree_widget();
    const QFontMetrics metrics(tree->font());
    for (const int column : {1, 2}) {
        CHECK((Qt::Alignment(tree->headerItem()->textAlignment(column)) & Qt::AlignRight) != 0);
        for (QTreeWidgetItemIterator it(tree); *it != nullptr; ++it) {
            if ((*it)->text(column).isEmpty()) {
                continue;  // a folder has no size of its own
            }
            INFO((*it)->text(0).toStdString() << " column " << column);
            CHECK((Qt::Alignment((*it)->textAlignment(column)) & Qt::AlignRight) != 0);
            CHECK(metrics.horizontalAdvance((*it)->text(column)) < tree->columnWidth(column));  // nothing cut off
        }
    }
}

TEST_CASE("ticked files of an archive are extracted with the buttons under the tree", "[ui][qt][preview][listing][chosen]") {
    Fixture f;
    write_bytes(f.dir / "pack.zip", fixtures::zip_store({{"docs/one.txt", fixtures::text("1")},
                                                        {"docs/two.txt", fixtures::text("2")},
                                                        {"top.txt", fixtures::text("top")}}));
    f.start();
    f.on();
    f.select("pack.zip");
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Archive; }));
    ui::ArchiveView* view = f.pane().archive_view();
    QPushButton* here = button(*view, "archive-button-here");
    auto* all = view->findChild<QCheckBox*>(QStringLiteral("archive-tick-all"));
    REQUIRE(all != nullptr);
    CHECK_FALSE(here->isEnabled());  // nothing ticked or selected
    CHECK(view->chosen_paths().empty());
    using Paths = std::vector<std::string>;

    // a folder's box stands for all in it; a file selected for its preview isn't what gets extracted then
    REQUIRE(view->set_ticked("docs", true));
    CHECK(view->ticked_paths() == Paths{"docs"});
    REQUIRE(view->set_ticked("docs/one.txt", false));
    REQUIRE(view->select_path("top.txt"));
    CHECK(view->ticked_paths() == Paths{"docs/two.txt"});
    CHECK(view->chosen_paths() == Paths{"docs/two.txt"});
    REQUIRE(wait_for([&] { return all->text() == QStringLiteral("1 selected"); }));
    CHECK(all->checkState() == Qt::PartiallyChecked);
    CHECK_FALSE(view->set_ticked("nothing.txt", true));

    REQUIRE(here->isEnabled());
    here->click();
    REQUIRE(wait_for([&] { return fs::exists(f.dir / "two.txt"); }));
    REQUIRE(wait_for([&] { return f.window->operations().running_count() == 0; }));
    CHECK(read_text(f.dir / "two.txt") == "2");
    CHECK_FALSE(fs::exists(f.dir / "one.txt"));
    CHECK_FALSE(fs::exists(f.dir / "top.txt"));

    // the box in the bar ticks everything, then clears it
    view->tick_all(false);
    CHECK(all->checkState() == Qt::Unchecked);
    CHECK(view->chosen_paths() == view->selected_paths());  // nothing ticked: the selected row
    all->click();
    CHECK(view->ticked_paths().size() == 2);
    CHECK(all->checkState() == Qt::Checked);
    all->click();
    CHECK(view->ticked_paths().empty());
}

TEST_CASE("a file in an archive without a preview shows as text or raw when asked for", "[ui][qt][preview][listing][showas]") {
    Fixture f;
    write_bytes(f.dir / "pack.zip", fixtures::zip_store({{"data.bin", fixtures::Bytes{'o', 'k', 0, 1, 2}},
                                                        {"docs/a.txt", fixtures::text("a")}}));
    f.start();
    f.on();
    f.select("pack.zip");
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Archive; }));
    ui::ArchiveView* view = f.pane().archive_view();
    REQUIRE(view->select_path("data.bin"));
    QPushButton* raw = button(*view, "archive-entry-as-raw");
    REQUIRE(wait_for([&] { return raw->isVisible(); }));
    raw->click();
    REQUIRE(wait_for([&] { return view->entry_text().startsWith(QStringLiteral("00000000  6f 6b 00 01 02")); }));
    REQUIRE(view->select_path("docs"));  // a folder offers nothing
    REQUIRE(wait_for([&] { return view->entry_message().startsWith(QStringLiteral("docs")); }));
    CHECK_FALSE(raw->isVisible());
    REQUIRE(view->select_path("data.bin"));
    REQUIRE(wait_for([&] { return raw->isVisible(); }));
    button(*view, "archive-entry-as-text")->click();
    REQUIRE(wait_for([&] { return view->entry_text().startsWith(QStringLiteral("ok")); }));
}

TEST_CASE("files in an archive are read one at a time, and a slow one can be cancelled", "[ui][qt][preview][listing][hang]") {
    Fixture f;
    write_bytes(f.dir / "pack.zip", fixtures::zip_store({{"a.txt", fixtures::text("A")},
                                                        {"b.txt", fixtures::text("B")},
                                                        {"c.txt", fixtures::text("C")}}));
    f.start();
    f.on();
    f.select("pack.zip");
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Archive; }));
    ui::ArchiveView* view = f.pane().archive_view();

    struct State {
        std::atomic<int> reading{0};
        std::atomic<int> most{0};
        std::atomic<int> started{0};
        std::atomic<bool> hold{true};
    };
    const auto state = std::make_shared<State>();
    ui::PreviewWindow::set_load_hook([state](const fs::path&, const std::stop_token& stop) {
        const int now = ++state->reading;
        ++state->started;
        for (int most = state->most.load(); now > most && !state->most.compare_exchange_weak(most, now);) {
        }
        while (state->hold && !stop.stop_requested()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        if (stop.stop_requested()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(150));  // it takes a moment to stop
        }
        --state->reading;
    });

    // walking through the files: each stopped one ends before the next is read
    REQUIRE(view->select_path("a.txt"));
    REQUIRE(wait_for([&] { return state->started == 1; }));
    REQUIRE(view->select_path("b.txt"));
    REQUIRE(wait_for([&] { return state->started == 2; }));
    REQUIRE(view->select_path("c.txt"));
    REQUIRE(wait_for([&] { return state->started == 3; }));
    CHECK(state->most == 1);

    // it takes long: it says so and offers to stop
    QPushButton* stop = button(*view, "archive-entry-stop");
    QPushButton* again = button(*view, "archive-entry-again");
    REQUIRE(wait_for([&] { return stop->isVisible(); }));
    CHECK(view->entry_message().startsWith(QStringLiteral("c.txt\nLoading")));
    CHECK_FALSE(again->isVisible());
    stop->click();
    CHECK(view->entry_message() == QStringLiteral("c.txt\nCancelled."));
    CHECK_FALSE(f.preview().loading_entry());
    CHECK_FALSE(stop->isVisible());
    REQUIRE(wait_for([&] { return state->reading == 0; }));  // the job really ends

    // and it can be read after all
    state->hold = false;
    REQUIRE(again->isVisible());
    again->click();
    REQUIRE(wait_for([&] { return view->entry_text() == QStringLiteral("C"); }));
    CHECK(state->most == 1);
}

TEST_CASE("a pipe is never opened for the preview, whatever its name", "[ui][qt][preview][hang]") {
    Fixture f;
    const std::vector<std::string> names = {"p.mp3", "p.mp4", "p.png", "p.pdf",  "p.zip", "p.7z",  "p.docx", "p.pages", "p.msg",
                                            "p.mod", "p.sid", "p.stl", "p.3mf", "p.cer", "p.class", "p.md", "p.txt"};
    for (const auto& name : names) {
        REQUIRE(::mkfifo((f.dir / name).c_str(), 0600) == 0);
    }
    write(f.dir / "real.txt", "real");
    f.start();
    f.on();
    for (const auto& name : names) {
        INFO(name);
        f.select(name);
        CHECK(wait_for([&] { return f.pane().message().startsWith(QString::fromStdString(name)) &&
                                    f.pane().message().contains(QStringLiteral("pipe, a device")); }, 3000));
        CHECK_FALSE(f.preview().loading());
    }
    f.select("real.txt");  // the positive control
    CHECK(wait_for([&] { return f.pane().text() == QStringLiteral("real"); }));
}

TEST_CASE("a PDF or Outlook message that doesn't fit in the free memory says so", "[ui][qt][preview][hang]") {
    Fixture f;
    write_bytes(f.dir / "a.pdf", fixtures::pdf(1));
    write(f.dir / "b.msg", std::string(5000, 'x'));
    f.start();
    f.on();
    ui::PreviewWindow::set_free_memory_for_tests(300);
    for (const char* name : {"a.pdf", "b.msg"}) {
        INFO(name);
        f.select(name);
        CHECK(wait_for([&] { return f.pane().message().startsWith(QString::fromLatin1(name)) &&
                                    f.pane().message().contains(QStringLiteral("too big to preview with the memory")); }));
    }
    ui::PreviewWindow::set_free_memory_for_tests(4ull << 30);
    f.select("a.pdf");  // the positive control
    CHECK(wait_for([&] { return f.pane().pdf_pages() == 1; }));
}

TEST_CASE("a file that is one huge line shows its start; checks and Format have all of it", "[ui][qt][preview][hang]") {
    Fixture f;
    const WholeTextLimits limits(256 * 1024, 0);
    std::string json = "[";
    while (json.size() < 1200 * 1024) {
        json += "{\"key\":\"value\",\"n\":12345},";
    }
    json += "0]";
    write(f.dir / "min.json", json);
    write(f.dir / "small.json", "{\"a\":1}");
    f.start();
    f.on();
    f.select("min.json");
    // the end of the line can't have been seen in the view: the check read the whole text
    REQUIRE(wait_for([&] { return f.pane().check_text().contains(QStringLiteral("Valid JSON")); }, 20000));
    CHECK(f.pane().text().size() < 120'000);
    CHECK(f.pane().text().startsWith(QStringLiteral("[{\"key\":\"value\"")));
    CHECK(f.pane().text().endsWith(QStringLiteral(" characters long; only its start is shown)")));
    QToolButton* edit = f.pane().button(QStringLiteral("preview-edit"));
    CHECK_FALSE(edit->isEnabled());  // a save from this view would lose the rest
    CHECK(edit->toolTip().contains(QStringLiteral("too long to edit")));
    // formatted it has ordinary lines: all of it shows, and it can be edited
    f.pane().format_text(PreviewPane::FormatAction::View);
    REQUIRE(wait_for([&] { return f.pane().text().size() > 1'000'000; }, 20000));
    CHECK(f.pane().text().trimmed().endsWith(QStringLiteral("0\n]")));
    CHECK(edit->isEnabled());
    f.select("small.json");  // the next file is a normal one again
    REQUIRE(wait_for([&] { return f.pane().text() == QStringLiteral("{\"a\":1}"); }));
    CHECK(edit->isEnabled());
}

TEST_CASE("huge lines between others are cut the same way however the text comes in", "[ui][qt][preview][whole-text][hang]") {
    Fixture f;
    const WholeTextLimits limits(100 * 1024, 0);  // the huge lines span several pieces
    const std::string content = long_text(200 * 1024) + "\n" + std::string(250 * 1024, 'a') + "\nbetween\n" +
                                std::string(150 * 1024, 'b') + "\n" + long_text(150 * 1024) + "\n" + std::string(20'000, 'c');
    write(f.dir / "mixed.txt", content);
    f.start();
    f.on();
    const QString whole = QString::fromStdString(content);
    const auto cut = preview::cut_long_lines(whole.toStdU16String());
    REQUIRE(cut.has_value());
    const QString expected = QString::fromStdU16String(*cut);
    REQUIRE(expected.count(QLatin1Char('\n')) == whole.count(QLatin1Char('\n')));
    f.select("mixed.txt");
    CHECK(wait_for([&] { return f.pane().text() == expected; }, 20000));
    // the line filter works on the whole text, and without it the view is as before
    f.pane().button(QStringLiteral("preview-line-filter"))->click();
    f.pane().set_line_filter(QStringLiteral("between"));
    CHECK(wait_for([&] { return f.pane().text().startsWith(QStringLiteral("between")); }));
    f.pane().set_line_filter({});
    CHECK(wait_for([&] { return f.pane().text() == expected; }));
}

TEST_CASE("the rest of a long text comes in pieces small enough for the window", "[ui][qt][preview][whole-text][hang]") {
    Fixture f;  // with the app's own piece size
    std::string content;
    while (content.size() < 3 * 1024 * 1024) {
        content += "a short line of text\n";
    }
    write(f.dir / "short-lines.txt", content);
    f.start();
    f.on();
    int most = 0;
    auto* view = f.pane().findChild<QPlainTextEdit*>(QStringLiteral("preview-text"));
    REQUIRE(view != nullptr);
    QObject::connect(view->document(), &QTextDocument::contentsChange, view,
                     [&most](int, int, int added) { most = std::max(most, added); });
    f.select("short-lines.txt");
    REQUIRE(wait_for([&] { return f.pane().text().size() == static_cast<qsizetype>(content.size()); }, 20000));
    CHECK(most > 0);
    CHECK(most <= 1100 * 1024);
}

TEST_CASE("a big Markdown file is rendered once, its start only", "[ui][qt][preview][markdown][hang]") {
    Fixture f;
    const WholeTextLimits limits(100 * 1024, 0);
    ui::PreviewWindow::hold_pieces_for_tests(true);
    std::string md;
    for (int i = 0; md.size() < 700 * 1024; ++i) {
        md += "## Head " + std::to_string(i) + "\n\nSome *text* in a paragraph.\n\n";
    }
    write(f.dir / "big.md", md);
    f.start();
    f.on();
    f.select("big.md");
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Markdown; }));
    const QPointer<QTextDocument> rendered = f.pane().markdown_view()->document();
    CHECK(f.pane().markdown_text().startsWith(QStringLiteral("Head 0")));
    CHECK(f.pane().markdown_text().endsWith(QStringLiteral("show it as text to read all of it)")));
    ui::PreviewWindow::hold_pieces_for_tests(false);
    f.preview().resume_pieces_for_tests();
    REQUIRE(wait_for([&] { return f.pane().text() == QString::fromStdString(md); }, 20000));  // the text has it all
    CHECK(rendered == f.pane().markdown_view()->document());  // not rendered again for each piece
}
