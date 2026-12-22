// The progress window and the Properties window. The scenarios in spec/features/ui/clipboard_and_progress.feature drive
// the same code through the main window; these cover what needs a second side or tab there (M8) and the details
// (several questions, "for all", Escape with two rows).
#include <QApplication>
#include <QCoreApplication>
#include <QDialogButtonBox>
#include <QElapsedTimer>
#include <QKeyEvent>
#include <QPushButton>
#include <QTest>
#include <QWindow>
#include <catch2/catch_test_macros.hpp>
#include <atomic>
#include <fstream>
#include <thread>

#include "core/fs_util.h"
#include "core/session.h"
#include "qt_app.h"
#include "temp_dir.h"
#include "ui/dialogs.h"
#include "ui/elided_label.h"
#include "ui/main_window.h"
#include "ui/operation_ui.h"
#include "ui/keep_above.h"
#include "ui/progress_window.h"
#include "ui/properties_window.h"
#include "ui/wayland_parent.h"

using namespace fileem;
using fileem::testing::TempDir;
namespace fs = std::filesystem;

namespace {
void write_file(const fs::path& p, const std::string& content) {
    fs::create_directories(p.parent_path());
    fileem::testing::write_file(p, content);
}
}  // namespace

namespace {

bool wait_for(const std::function<bool()>& done) {
    QElapsedTimer t;
    t.start();
    while (!done() && t.elapsed() < 10000) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    }
    return done();
}

std::string read(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(in)), {});
}

struct Fixture {
    TempDir tmp;
    ui::Services services{nullptr};
    QWidget owner;
    ui::OperationUi ops{services, &owner};

    ops::Handle copy(const std::string& from, const std::string& to, int files = 1) {
        std::vector<fs::path> sources;
        for (int i = 0; i < files; ++i) {
            const std::string name = i == 0 ? "a.txt" : "b" + std::to_string(i) + ".txt";
            write_file(tmp.path() / from / name, from + name);
            write_file(tmp.path() / to / name, "old");
            sources.push_back(tmp.path() / from / name);
        }
        return ops.run(ops::Kind::Copy, sources, tmp.path() / to, nullptr);
    }
    bool asks(const ops::Handle& h) {
        return wait_for([&] {
            ui::ProgressWindow* pw = ops.progress_window();
            return pw != nullptr && pw->is_asking(ops.row_id(h));
        });
    }
};

}  // namespace

TEST_CASE("two operations ask at once and are answered on their own", "[ui][qt][ops]") {
    testing::qt_app();
    Fixture f;
    const ops::Handle first = f.copy("f1", "t1");
    const ops::Handle second = f.copy("f2", "t2");
    REQUIRE(f.asks(first));
    REQUIRE(f.asks(second));
    ui::ProgressWindow& pw = *f.ops.progress_window();
    CHECK(pw.windowTitle() == QStringLiteral("2 operations in progress"));
    CHECK(pw.row_icon(f.ops.row_id(first)) == QStringLiteral("mdi2c-content-copy"));
    CHECK(!pw.pause_button(f.ops.row_id(first))->isEnabled());  // a question is open: Pause waits

    pw.conflict_button(f.ops.row_id(first), QStringLiteral("Skip"))->click();
    REQUIRE(wait_for([&] { return first.is_done(); }));
    CHECK(f.ops.progress_visible());
    CHECK(pw.is_asking(f.ops.row_id(second)));
    CHECK(read(f.tmp.path() / "t1/a.txt") == "old");

    pw.conflict_button(f.ops.row_id(second), QStringLiteral("Replace"))->click();
    REQUIRE(wait_for([&] { return second.is_done() && !f.ops.progress_visible(); }));
    CHECK(read(f.tmp.path() / "t2/a.txt") == "f2a.txt");
}

// Asked for 2026-12-22: each kind of operation has its own icon, in its row and in its dialogs.
TEST_CASE("every kind of operation has its own icon", "[ui][ops]") {
    const auto name = [](ops::Kind k) { return std::string(ui::mdi::id(ui::operation_icon(k)).toStdString()); };
    CHECK(name(ops::Kind::Copy) == "mdi2c-content-copy");
    CHECK(name(ops::Kind::Move) == "mdi2f-file-move");
    CHECK(name(ops::Kind::Trash) == "mdi2d-delete");
    CHECK(name(ops::Kind::Delete) == "mdi2d-delete-forever");
    CHECK(name(ops::Kind::Compress) == "mdi2a-archive-arrow-down-outline");
    CHECK(name(ops::Kind::Extract) == "mdi2a-archive-arrow-up-outline");
    CHECK(name(ops::Kind::ExtractToFolder) == name(ops::Kind::Extract));
}

TEST_CASE("Keep both with 'for all' answers the remaining conflicts too", "[ui][qt][ops]") {
    testing::qt_app();
    Fixture f;
    const ops::Handle h = f.copy("from", "to", 3);
    REQUIRE(f.asks(h));
    ui::ProgressWindow& pw = *f.ops.progress_window();
    pw.all_check(f.ops.row_id(h))->setChecked(true);
    pw.conflict_button(f.ops.row_id(h), QStringLiteral("Keep both"))->click();
    REQUIRE(wait_for([&] { return h.is_done(); }));
    CHECK(h.state() == ops::State::Succeeded);
    CHECK(read(f.tmp.path() / "to/a (2).txt") == "froma.txt");
    CHECK(read(f.tmp.path() / "to/b1 (2).txt") == "fromb1.txt");
    CHECK(read(f.tmp.path() / "to/b2 (2).txt") == "fromb2.txt");
    CHECK(read(f.tmp.path() / "to/a.txt") == "old");
}

TEST_CASE("Escape cancels only when one row is shown; closing cancels all", "[ui][qt][ops]") {
    testing::qt_app();
    Fixture f;
    const ops::Handle first = f.copy("f1", "t1");
    const ops::Handle second = f.copy("f2", "t2");
    REQUIRE(f.asks(first));
    REQUIRE(f.asks(second));
    ui::ProgressWindow& pw = *f.ops.progress_window();
    QKeyEvent esc(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
    QCoreApplication::sendEvent(&pw, &esc);
    QCoreApplication::processEvents();
    CHECK(!first.is_cancelled());  // two rows: Escape could hit the wrong one
    CHECK(!second.is_cancelled());

    pw.close();
    REQUIRE(wait_for([&] { return first.is_done() && second.is_done() && !f.ops.progress_visible(); }));
    CHECK(first.state() == ops::State::Cancelled);
    CHECK(second.state() == ops::State::Cancelled);
    CHECK(read(f.tmp.path() / "t1/a.txt") == "old");
    CHECK(read(f.tmp.path() / "t2/a.txt") == "old");
}

TEST_CASE("cancel_all stops every operation while the event loop runs", "[ui][qt][ops]") {
    testing::qt_app();
    Fixture f;
    const ops::Handle first = f.copy("f1", "t1");
    const ops::Handle second = f.copy("f2", "t2");
    REQUIRE(f.asks(first));
    REQUIRE(f.asks(second));
    int result = -1;
    f.ops.cancel_all(std::chrono::seconds(10), [&](bool all) { result = all ? 1 : 0; });
    REQUIRE(wait_for([&] { return result >= 0; }));
    CHECK(result == 1);
    CHECK(first.await_stopped(std::chrono::milliseconds(0)));
    CHECK(second.await_stopped(std::chrono::milliseconds(0)));
    REQUIRE(wait_for([&] { return f.ops.running_count() == 0 && !f.ops.progress_visible(); }));
}

TEST_CASE("the Properties window totals several items, a link shows its target", "[ui][qt]") {
    testing::qt_app();
    Fixture f;
    write_file(f.tmp.path() / "d/one.txt", std::string(1000, 'x'));
    write_file(f.tmp.path() / "d/sub/two.txt", std::string(500, 'y'));
    write_file(f.tmp.path() / "t.txt", "abc");
    fs::create_symlink(f.tmp.path() / "t.txt", f.tmp.path() / "l");
    ui::PropertiesWindow several(f.services, &f.owner, {f.tmp.path() / "d", f.tmp.path() / "t.txt"});
    CHECK(several.windowTitle() == QStringLiteral("2 items Properties"));
    REQUIRE(wait_for([&] { return several.counted(); }));
    CHECK(several.value(QStringLiteral("size")) == QStringLiteral("1.47 KB (1,503 bytes)"));
    CHECK(several.value(QStringLiteral("contains")) == QStringLiteral("3 files, 2 folders"));  // each folder counts
    CHECK(several.value(QStringLiteral("selected")) == QStringLiteral("1 files, 1 folders"));
    ui::PropertiesWindow link(f.services, &f.owner, {f.tmp.path() / "l"});
    // read by the window's job, never on the UI thread (UIB-3)
    const QString target = QString::fromStdString((f.tmp.path() / "t.txt").string());
    REQUIRE(wait_for([&] { return link.value(QStringLiteral("link-target")) == target; }));
    CHECK(link.value(QStringLiteral("link-target")) == target);
    ui::PropertiesWindow file(f.services, &f.owner, {f.tmp.path() / "t.txt"});
    REQUIRE(wait_for([&] { return file.counted(); }));
    CHECK(file.value(QStringLiteral("size")) == QStringLiteral("3 bytes"));
    CHECK(file.value(QStringLiteral("type")) != QString());
    CHECK(file.measure_job().cancelled() == false);
}

// ---- finding 1: the progress window stays usable under a window-modal dialog ----

TEST_CASE("a row question can be answered while a modal dialog is open on the main window", "[ui][qt][ops]") {
    testing::qt_app();
    Fixture f;
    f.owner.show();
    const ops::Handle h = f.copy("f1", "t1");
    REQUIRE(f.asks(h));
    ui::ProgressWindow& pw = *f.ops.progress_window();
    pw.show();
    // like rename, the error lists and the quit question: window-modal on the main window
    QDialog* modal = ui::dialogs::error(&f.owner, "Busy", "A dialog is open.");
    REQUIRE(wait_for([&] { return modal->isVisible() && pw.isVisible(); }));

    QPushButton* skip = pw.conflict_button(f.ops.row_id(h), QStringLiteral("Skip"));
    // through the window system, like a real click: click() and QTest's widget overload bypass the blocking
    QTest::mouseClick(pw.windowHandle(), Qt::LeftButton, Qt::NoModifier, skip->mapTo(&pw, skip->rect().center()));
    REQUIRE(wait_for([&] { return h.is_done(); }));
    CHECK(read(f.tmp.path() / "t1/a.txt") == "old");
    modal->close();
}

TEST_CASE("the progress window is kept above the main window", "[ui][qt][ops]") {
    testing::qt_app();
    Fixture f;
    f.owner.show();
    const ops::Handle h = f.copy("f1", "t1");
    REQUIRE(f.asks(h));
    ui::ProgressWindow& pw = *f.ops.progress_window();
    auto* keep = ui::KeepAbove::of(&pw);
    REQUIRE(keep != nullptr);
    const int before = keep->raised();
    QEvent activate(QEvent::WindowActivate);
    QCoreApplication::sendEvent(&f.owner, &activate);
    CHECK(keep->raised() == before + 1);
    // Wayland ignores raise(): there the compositor is told the parent (what it does: the [.wayland] test)
    CHECK(ui::WaylandParent::of(&pw) != nullptr);
    // but never Qt, which would let a modal dialog on the main window block the rows
    CHECK(pw.windowHandle()->transientParent() == nullptr);
    pw.conflict_button(f.ops.row_id(h), QStringLiteral("Skip"))->click();
    REQUIRE(wait_for([&] { return h.is_done(); }));
}

// Needs a Wayland compositor, so it is hidden and run by hand:
//   FILEEM_TEST_QPA=wayland build/<preset>/tests/unit/fileem_unit_tests "[.wayland]"
// (FILEEM_WAYLAND_HOLD_MS=<ms> keeps the windows open, to look at them or to ask the compositor for their order).
TEST_CASE("the compositor is told the progress window's parent each time it shows", "[.wayland]") {
    testing::qt_app();
    REQUIRE(QGuiApplication::platformName().startsWith(QStringLiteral("wayland")));
    Fixture f;
    f.owner.setWindowTitle(QStringLiteral("owner"));
    f.owner.resize(900, 600);
    f.owner.show();
    REQUIRE(QTest::qWaitForWindowExposed(&f.owner));
    const ops::Handle h = f.copy("f1", "t1");
    REQUIRE(f.asks(h));
    ui::ProgressWindow& pw = *f.ops.progress_window();
    auto* link = ui::WaylandParent::of(&pw);
    REQUIRE(link != nullptr);
    REQUIRE(QTest::qWaitForWindowExposed(&pw));
    const int first = link->linked();
    CHECK(first > 0);
    pw.hide();  // like the end of the last operation; the next one shows the same window, with a new toplevel
    QTest::qWait(50);
    pw.show();
    REQUIRE(QTest::qWaitForWindowExposed(&pw));
    CHECK(link->linked() > first);
    CHECK(pw.windowHandle()->transientParent() == nullptr);
    QTest::qWait(qEnvironmentVariableIntValue("FILEEM_WAYLAND_HOLD_MS"));
    pw.conflict_button(f.ops.row_id(h), QStringLiteral("Skip"))->click();
    REQUIRE(wait_for([&] { return h.is_done(); }));
}

// ---- findings 2 and 6: quitting with operations running ----

namespace {

QDialog* shown_dialog() {
    for (QWidget* w : QApplication::topLevelWidgets()) {
        auto* d = qobject_cast<QDialog*>(w);
        if (d != nullptr && d->isVisible() && d->objectName() == QStringLiteral("dialog")) {
            return d;
        }
    }
    return nullptr;
}

void click_in_dialog(const QString& text) {
    REQUIRE(wait_for([] { return shown_dialog() != nullptr; }));
    for (QPushButton* b : shown_dialog()->findChildren<QPushButton*>()) {
        if (b->text() == text) {
            b->click();
            return;
        }
    }
    FAIL("no button " << text.toStdString());
}

// Qt ends exec() when the last visible top-level window with WA_QuitOnClose closes (the signal is
// only emitted inside exec(), which tests don't run): so none may stay visible after the main window.
std::string quit_blockers() {
    std::string out;
    for (QWidget* w : QApplication::topLevelWidgets()) {
        if (w->isVisible() && w->parentWidget() == nullptr && w->testAttribute(Qt::WA_QuitOnClose)) {
            out += std::string(w->metaObject()->className()) + " " + w->objectName().toStdString() + "; ";
        }
    }
    return out;
}

std::size_t part_files(const fs::path& dir) {
    std::size_t n = 0;
    for (const auto& e : fs::recursive_directory_iterator(dir)) {
        n += e.path().filename().string().find(".fileem-") == 0 ? 1 : 0;
    }
    return n;
}

struct QuitFixture {
    TempDir tmp;
    std::unique_ptr<ui::MainWindow> window;
    QuitFixture() {
        qputenv("FILEEM_CONFIG_DIR", QByteArray::fromStdString(tmp.path().string() + "/config"));
        window = std::make_unique<ui::MainWindow>(Session::load(tmp.path() / "session.properties"));
        window->show();
        write_file(tmp.path() / "from/a.txt", "new");
        write_file(tmp.path() / "to/a.txt", "old");
    }
};

}  // namespace

TEST_CASE("Stop and quit cancels the operations, keeps the UI alive and closes the window", "[ui][qt][ops]") {
    testing::qt_app();
    QuitFixture f;
    ui::OperationUi& ops = f.window->operations();
    const ops::Handle h = ops.run(ops::Kind::Copy, {f.tmp.path() / "from/a.txt"}, f.tmp.path() / "to", nullptr);
    REQUIRE(
        wait_for([&] { return ops.progress_window() != nullptr && ops.progress_window()->is_asking(ops.row_id(h)); }));

    REQUIRE(ops.progress_visible());  // the row's window is still on screen when the main window closes
    f.window->close();                // asks first
    CHECK(f.window->isVisible());
    click_in_dialog(QStringLiteral("Stop and quit"));
    CHECK(f.window->windowTitle().contains(QStringLiteral("Stopping")));
    CHECK(f.window->isVisible());  // closes only after the operation's cleanup

    REQUIRE(wait_for([&] { return !f.window->isVisible(); }));
    CHECK(h.state() == ops::State::Cancelled);
    CHECK(read(f.tmp.path() / "to/a.txt") == "old");
    CHECK(part_files(f.tmp.path() / "to") == 0);
    CHECK(!f.window->operations_abandoned());
    // the application quits: the progress window must not keep exec() running
    CHECK(quit_blockers() == "");
    CHECK(!ops.progress_visible());
}

TEST_CASE("an operation that ignores the cancel is abandoned after the quit timeout", "[ui][qt][ops]") {
    testing::qt_app();
    QuitFixture f;
    f.window->set_quit_timeout(std::chrono::milliseconds(200));
    std::mutex mutex;
    std::condition_variable cv;
    bool release = false;
    // a conflict handler that never looks at the stop request, like a thread stuck in a kernel read
    auto handler = std::make_shared<ops::FunctionConflictHandler>([&](const fs::path&, const fs::path&) {
        std::unique_lock lock(mutex);
        cv.wait(lock, [&] { return release; });
        return ops::Decision{ops::Resolution::Cancel, false};
    });
    ops::FileOperation op(ops::Kind::Copy, {f.tmp.path() / "from/a.txt"}, f.tmp.path() / "to", handler);
    const ops::Handle h = f.window->operations().start(op, nullptr);

    REQUIRE(wait_for([&] { return f.window->operations().progress_visible(); }));  // its row appears after 350 ms
    f.window->close();
    click_in_dialog(QStringLiteral("Stop and quit"));
    REQUIRE(wait_for([&] { return !f.window->isVisible(); }));
    CHECK(quit_blockers() == "");  // exec() returns, so main() reaches quick_exit
    CHECK(!f.window->operations().progress_visible());
    CHECK(f.window->operations_abandoned());
    f.window->prepare_abandon();  // main() then ends the process without joining the thread
    CHECK(!h.is_done());

    {
        const std::lock_guard lock(mutex);
        release = true;
    }
    cv.notify_all();
    REQUIRE(wait_for([&] { return h.is_done(); }));
    CHECK(read(f.tmp.path() / "to/a.txt") == "old");  // the original survived
    CHECK(part_files(f.tmp.path() / "to") == 0);
}

// ---- finding 3: Alt+Enter with nothing selected shows the folder's Properties ----

TEST_CASE("Properties with nothing selected shows the current folder", "[ui][qt]") {
    testing::qt_app();
    QuitFixture f;
    fs::create_directories(f.tmp.path() / "empty");
    f.window->tab()->navigate_to(f.tmp.path() / "empty");
    REQUIRE(wait_for([&] { return f.window->tab()->current_dir() == f.tmp.path() / "empty" && !f.window->busy(); }));
    f.window->tab()->focus_table();
    QTest::keyClick(QApplication::focusWidget(), Qt::Key_Return, Qt::AltModifier);
    REQUIRE(wait_for([&] { return !f.window->properties_windows().empty(); }));
    CHECK(f.window->properties_windows().back()->paths() == std::vector<fs::path>{f.tmp.path() / "empty"});
}

// ---- finding 4: closing the Properties window stops a walk in progress ----

TEST_CASE("closing the Properties window stops a folder walk that is still running", "[ui][qt]") {
    testing::qt_app();
    TempDir tmp;
    fs::create_directories(tmp.path() / "big");
    ui::Services services{nullptr};
    QWidget owner;
    std::atomic<bool> saw_stop{false};
    std::atomic<bool> walking{false};
    ui::PropertiesWindow::set_measure_for_tests(
        [&](const std::vector<fs::path>&, std::stop_token stop, const std::function<void(const Totals&)>&) {
            walking = true;
            while (!stop.stop_requested()) {
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
            }
            saw_stop = true;
            return Totals{};
        });
    auto* w = new ui::PropertiesWindow(services, &owner, {tmp.path() / "big"});
    QPointer<ui::PropertiesWindow> guard(w);
    const JobHandle job = w->measure_job();
    REQUIRE(wait_for([&] { return walking.load(); }));  // the job reads the folder's entry first (UIB-3)
    QCoreApplication::processEvents();
    CHECK(!job.finished());  // the walk is running now
    CHECK(!saw_stop);
    delete w;  // what closing does (WA_DeleteOnClose)
    CHECK(job.cancelled());
    REQUIRE(job.wait(std::chrono::seconds(5)));
    CHECK(saw_stop);
    QCoreApplication::processEvents();  // a late result must not reach the deleted window
    ui::PropertiesWindow::set_measure_for_tests(nullptr);
}

// ---- UIB-3: the Properties window reads nothing on the UI thread ----

namespace {
std::thread::id g_ui_thread;
std::atomic<int> g_ui_reads{0};
void count_ui_read(const fs::path&) {
    if (std::this_thread::get_id() == g_ui_thread) {
        ++g_ui_reads;
    }
}
}  // namespace

// It used to stat every path, read link targets and look up owners in its constructor: a dead mount froze the app.
TEST_CASE("the Properties window reads entries, link targets and owners off the UI thread", "[ui][qt]") {
    testing::qt_app();
    TempDir tmp;
    write_file(tmp.path() / "f.txt", "hello");
    fs::create_directories(tmp.path() / "d" / "sub");
    write_file(tmp.path() / "d" / "sub" / "x.bin", "12");
    std::error_code ec;
    fs::create_symlink(tmp.path() / "f.txt", tmp.path() / "l", ec);
    const bool links = !ec;
    ui::Services services{nullptr};
    QWidget owner;
    g_ui_thread = std::this_thread::get_id();
    g_ui_reads = 0;
    FileEntry::set_read_observer_for_tests(&count_ui_read);
    const auto value = [](ui::PropertiesWindow* w, const char* field) { return w->value(QString::fromLatin1(field)); };

    SECTION("a file") {
        auto* w = new ui::PropertiesWindow(services, &owner, {tmp.path() / "f.txt"});
        CHECK(g_ui_reads == 0);
        CHECK(value(w, "type").isEmpty());  // read by the job
        REQUIRE(wait_for([&] { return !value(w, "type").isEmpty() && value(w, "attributes") != "…"; }));
        CHECK(value(w, "location") == QString::fromStdString(tmp.path().string()));
        CHECK(value(w, "size").startsWith(QStringLiteral("5 bytes")));
        CHECK(!value(w, "attributes").isEmpty());
        CHECK(w->counted());
        delete w;
    }
    SECTION("a folder is read, then counted") {
        auto* w = new ui::PropertiesWindow(services, &owner, {tmp.path() / "d"});
        CHECK(g_ui_reads == 0);
        REQUIRE(wait_for([&] { return w->counted(); }));
        CHECK(value(w, "type") == QStringLiteral("Folder"));
        CHECK(value(w, "contains") == QStringLiteral("1 files, 1 folders"));
        delete w;
    }
    SECTION("a link's target") {
        if (!links) {
            SKIP("no symlinks here");
        }
        auto* w = new ui::PropertiesWindow(services, &owner, {tmp.path() / "l"});
        CHECK(g_ui_reads == 0);
        REQUIRE(wait_for([&] { return !value(w, "link-target").isEmpty() && value(w, "link-target") != "…"; }));
        CHECK(value(w, "link-target") == QString::fromStdString((tmp.path() / "f.txt").string()));
        delete w;
    }
    SECTION("several items") {
        auto* w = new ui::PropertiesWindow(services, &owner, {tmp.path() / "f.txt", tmp.path() / "d"});
        CHECK(g_ui_reads == 0);
        REQUIRE(wait_for([&] { return w->counted(); }));
        CHECK(value(w, "selected") == QStringLiteral("1 files, 1 folders"));
        delete w;
    }
    SECTION("listed entries show at once") {
        FileEntry::set_read_observer_for_tests(nullptr);
        std::vector<FileEntry> listed{FileEntry::read(tmp.path() / "f.txt")};
        FileEntry::set_read_observer_for_tests(&count_ui_read);
        auto* w = new ui::PropertiesWindow(services, &owner, {tmp.path() / "f.txt"}, listed);
        CHECK(value(w, "type") == QString::fromStdString(listed[0].type()));
        CHECK(value(w, "size").startsWith(QStringLiteral("5 bytes")));
        REQUIRE(wait_for([&] { return value(w, "attributes") != "…"; }));  // the owner comes from the job
        CHECK(value(w, "attributes") == QString::fromStdString(listed[0].attributes()));
        CHECK(g_ui_reads == 0);
        delete w;
    }
    QCoreApplication::processEvents();
    FileEntry::set_read_observer_for_tests(nullptr);
    CHECK(g_ui_reads == 0);
}

// ---- Properties windows are not blocked by a modal dialog, and go with the main window ----

TEST_CASE("a Properties window stays usable under a modal dialog and closes with the main window", "[ui][qt]") {
    testing::qt_app();
    QuitFixture f;
    write_file(f.tmp.path() / "p.txt", "x");
    f.window->show_properties({f.tmp.path() / "p.txt"});
    REQUIRE(wait_for([&] { return !f.window->properties_windows().empty(); }));
    ui::PropertiesWindow* pw = f.window->properties_windows().back();
    QDialog* modal = ui::dialogs::error(f.window.get(), "Busy", "A dialog is open.");
    REQUIRE(wait_for([&] { return modal->isVisible() && pw->isVisible(); }));

    QPushButton* close =
        pw->findChild<QDialogButtonBox*>(QStringLiteral("properties-close"))->button(QDialogButtonBox::Close);
    QTest::mouseClick(pw->windowHandle(), Qt::LeftButton, Qt::NoModifier, close->mapTo(pw, close->rect().center()));
    CHECK(wait_for([&] { return f.window->properties_windows().empty(); }));  // the click got through

    f.window->show_properties({f.tmp.path() / "p.txt"});
    QPointer<ui::PropertiesWindow> again = f.window->properties_windows().back();
    modal->close();
    QCoreApplication::processEvents();
    f.window->close();
    CHECK(wait_for([&] { return again.isNull(); }));
    CHECK(quit_blockers() == "");
}

TEST_CASE("a long path loses its start instead of widening the progress window", "[ui][qt][ops]") {
    testing::qt_app();
    Fixture f;
    const ops::Handle short_one = f.copy("f1", "t1");
    REQUIRE(f.asks(short_one));
    const int width = f.ops.progress_window()->width();
    f.ops.progress_window()->conflict_button(f.ops.row_id(short_one), QStringLiteral("Skip"))->click();
    REQUIRE(wait_for([&] { return short_one.is_done() && !f.ops.progress_visible(); }));

    // a file deep in long folder names is copied first, then the question for the next one keeps the row open with
    // the long path as the current item
    std::string deep;  // ~200 characters: long for the window, and the whole path within Windows' 260
    for (int i = 0; i < 5; ++i) {
        deep += (i == 0 ? "" : "/") + std::string(40, static_cast<char>('a' + i));
    }
    const fs::path long_file = f.tmp.path() / deep / "long.txt";
    write_file(long_file, "long");
    write_file(f.tmp.path() / "f2/b.txt", "new");
    write_file(f.tmp.path() / "t2/b.txt", "old");
    const ops::Handle long_one =
        f.ops.run(ops::Kind::Copy, {long_file, f.tmp.path() / "f2/b.txt"}, f.tmp.path() / "t2", nullptr);
    REQUIRE(f.asks(long_one));
    ui::ProgressWindow& pw = *f.ops.progress_window();
    QCoreApplication::processEvents();
    const int row = f.ops.row_id(long_one);
    CHECK(pw.current_text(row).toStdString() == fs_util::to_utf8(long_file));
    CHECK(pw.width() == width);  // the same width as for a short path
    CHECK(pw.current_shown(row).startsWith(QChar(0x2026)));  // "…": the start goes, the file name stays
    CHECK(pw.current_shown(row).endsWith(QStringLiteral("long.txt")));
    // the question's paths too
    auto* source = pw.findChild<ui::ElidedLabel*>(QStringLiteral("conflict-source"));
    REQUIRE(source != nullptr);
    CHECK(source->full_text().endsWith(QStringLiteral("b.txt")));
    CHECK(source->toolTip() == source->full_text());  // the whole path is a hover away
    CHECK(source->fontMetrics().horizontalAdvance(source->text()) <= source->contentsRect().width());
    pw.conflict_button(row, QStringLiteral("Skip"))->click();
    REQUIRE(wait_for([&] { return long_one.is_done(); }));
}

TEST_CASE("an elided label cuts from the left, keeps the whole text and asks for no width", "[ui][qt]") {
    testing::qt_app();
    ui::ElidedLabel label;
    label.resize(200, 20);
    label.show();  // a hidden widget gets its resize events only when shown
    const QString path = QStringLiteral("/home/someone/") + QString(200, QLatin1Char('x')) + QStringLiteral("/file.txt");
    label.set_full_text(path);
    CHECK(label.full_text() == path);
    CHECK(label.text().startsWith(QChar(0x2026)));
    CHECK(label.text().endsWith(QStringLiteral("file.txt")));
    CHECK(label.sizeHint().width() == 0);
    // wide enough: the whole text, no ellipsis
    label.set_full_text(QStringLiteral("a.txt"));
    CHECK(label.text() == QStringLiteral("a.txt"));
    // wider again after a resize: more of the start comes back
    label.set_full_text(path);
    const int shown_narrow = static_cast<int>(label.text().size());
    label.resize(400, 20);
    CHECK(label.text().size() > shown_narrow);
}
