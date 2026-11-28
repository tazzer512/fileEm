// The search window (M13): what the scenarios of spec/features/ui/search_window.feature don't reach: closing a window
// stops its walk, Escape stops first and closes second, and the main window takes its search windows along.
#include <QApplication>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QLineEdit>
#include <QTest>
#include <atomic>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <fstream>
#include <thread>

#include "core/session.h"
#include "qt_app.h"
#include "temp_dir.h"
#include "ui/main_window.h"
#include "ui/search_window.h"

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
    /// Set by the pace hook once the held walk saw its stop request.
    std::shared_ptr<std::atomic<bool>> released = std::make_shared<std::atomic<bool>>(false);

    Fixture() {
        testing::qt_app();
        fs::create_directories(tmp.path() / "home");
        fs::create_directories(tmp.path() / "config");
        qputenv("HOME", QByteArray::fromStdString((tmp.path() / "home").string()));
        qputenv("USERPROFILE", QByteArray::fromStdString((tmp.path() / "home").string()));
        qputenv("FILEEM_CONFIG_DIR", QByteArray::fromStdString((tmp.path() / "config").string()));
        qputenv("FILEEM_NO_LAUNCH", "1");
        for (const char* name : {"a.txt", "b.txt", "c.txt"}) {
            std::ofstream(tmp.path() / name) << "x";
        }
        window = std::make_unique<ui::MainWindow>(Session::load(tmp.path() / "config" / "session.properties"));
        window->show();
        REQUIRE(wait_for([&] { return !window->busy(); }));
    }
    ~Fixture() { ui::SearchWindow::set_pace_for_tests(nullptr); }

    /// The walk stops after its first result until the search is stopped.
    void hold_after_first() {
        auto flag = released;
        ui::SearchWindow::set_pace_for_tests([flag](std::size_t, const std::stop_token& stop) {
            while (!stop.stop_requested()) {
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            flag->store(true);
        });
    }

    /// Starts searching for `pattern` in a new window and waits for the first result.
    ui::SearchWindow* start_held(const std::string& pattern) {
        hold_after_first();
        ui::SearchWindow* w = window->search(tmp.path());
        REQUIRE(w != nullptr);
        w->pattern_box()->lineEdit()->setText(QString::fromStdString(pattern));
        QTest::keyClick(w->pattern_box()->lineEdit(), Qt::Key_Return);
        REQUIRE(wait_for([&] { return w->running() && !w->shown_paths().empty(); }));
        return w;
    }
};

}  // namespace

TEST_CASE("closing a search window stops its walk and forgets the window", "[search][ui]") {
    Fixture f;
    ui::SearchWindow* w = f.start_held("*");
    REQUIRE(f.window->searches().size() == 1);
    w->close();
    CHECK(wait_for([&] { return f.released->load(); }));  // the walk saw the stop request
    CHECK(wait_for([&] { return f.window->searches().empty(); }));  // deleted on close, and forgotten
}

TEST_CASE("Escape stops a running search first and closes the window next", "[search][ui]") {
    Fixture f;
    ui::SearchWindow* w = f.start_held("*");
    QPointer<ui::SearchWindow> guard(w);
    QTest::keyClick(w->pattern_box()->lineEdit(), Qt::Key_Escape);
    CHECK_FALSE(w->running());
    CHECK(w->isVisible());
    CHECK(w->status_text().startsWith(QStringLiteral("Stopped.")));
    CHECK(wait_for([&] { return f.released->load(); }));
    CHECK_FALSE(w->shown_paths().empty());  // the results so far stay
    QTest::keyClick(w->pattern_box()->lineEdit(), Qt::Key_Escape);
    CHECK(wait_for([&] { return guard.isNull(); }));
}

TEST_CASE("the Search button turns into Stop while a search runs", "[search][ui]") {
    Fixture f;
    ui::SearchWindow* w = f.start_held("*.txt");
    CHECK(w->go_button()->text() == QStringLiteral("Stop"));
    w->go_button()->click();
    CHECK_FALSE(w->running());
    CHECK(w->go_button()->text() == QStringLiteral("Search"));
    CHECK(wait_for([&] { return f.released->load(); }));
}

TEST_CASE("a search with nothing to look for says so and finds nothing", "[search][ui]") {
    Fixture f;
    ui::SearchWindow* w = f.window->search(f.tmp.path());
    w->pattern_box()->lineEdit()->setText(QStringLiteral("  "));
    QTest::keyClick(w->pattern_box()->lineEdit(), Qt::Key_Return);
    CHECK_FALSE(w->running());
    CHECK(w->shown_paths().empty());
    CHECK(w->status_text() == QStringLiteral("Type a name or a pattern to search for."));
    CHECK(f.window->search_history().items().empty());  // nothing was searched: not remembered
}

TEST_CASE("closing the main window closes its search windows, also one that is searching", "[search][ui]") {
    Fixture f;
    ui::SearchWindow* w = f.start_held("*");
    QPointer<ui::SearchWindow> guard(w);
    QPointer<ui::SearchWindow> idle(f.window->search(f.tmp.path()));
    f.window->close();
    CHECK(wait_for([&] { return guard.isNull() && idle.isNull(); }));
    CHECK(wait_for([&] { return f.released->load(); }));  // the walk notices the stop on its own thread
}

TEST_CASE("no search window opens without a folder", "[search][ui]") {
    Fixture f;
    CHECK(f.window->search({}) == nullptr);
    CHECK(f.window->searches().empty());
}
