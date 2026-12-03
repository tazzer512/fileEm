// The search window (M13): what the scenarios of spec/features/ui/search_window.feature don't reach: closing a window
// stops its walk, Escape stops first and closes second, and the main window takes its search windows along.
#include <QApplication>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QLabel>
#include <QLineEdit>
#include <QTest>
#include <atomic>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <fstream>
#include <thread>

#include "core/fs_util.h"
#include "core/session.h"
#include "qt_app.h"
#include "temp_dir.h"
#include "ui/main_window.h"
#include "platform/shell.h"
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

// Asked for 2026-12-02: Enter typed in the field did nothing. An editable combo box keeps the keyboard focus itself
// (its line edit's focus proxy is the box), so real key presses arrive at the box, not at the line edit the tests
// used to send them to.
TEST_CASE("Enter where the typing goes (the pattern box) starts the search", "[search][ui]") {
    Fixture f;
    ui::SearchWindow* w = f.window->search(f.tmp.path());
    REQUIRE(w != nullptr);
    QTest::keyClicks(w->pattern_box(), QStringLiteral("*"));  // typed into the box: it reaches the line edit
    CHECK(w->pattern_box()->lineEdit()->text() == QStringLiteral("*"));
    f.hold_after_first();
    QTest::keyClick(w->pattern_box(), Qt::Key_Return);
    CHECK(wait_for([&] { return w->running() || !w->shown_paths().empty(); }));
    w->stop();
    QTest::keyClick(w->pattern_box(), Qt::Key_Enter, Qt::KeypadModifier);  // the keypad's Enter too
    CHECK(wait_for([&] { return w->running() || !w->shown_paths().empty(); }));
    w->stop();
}

// C++ only (asked for 2026-12-02): Open in terminal on a result, in its folder (recorded, never launched in tests).
TEST_CASE("Open in terminal on a search result opens it in the result's folder", "[search][ui]") {
    Fixture f;
    fs::create_directories(f.tmp.path() / "sub" / "deeper");
    std::ofstream(f.tmp.path() / "sub" / "note.txt") << "x";
    ui::SearchWindow* w = f.window->search(f.tmp.path());
    REQUIRE(w != nullptr);
    w->pattern_box()->lineEdit()->setText(QStringLiteral("note.txt deeper"));
    QTest::keyClick(w->pattern_box(), Qt::Key_Return);
    REQUIRE(wait_for([&] { return !w->running() && w->shown_paths().size() == 2; }));
    platform::Shell::clear_launched();

    w->select_rows({w->row_of("note.txt")});
    w->run_command("terminal");
    w->select_rows({w->row_of("deeper")});
    w->run_command("terminal");
    const std::string sub = fs_util::to_utf8(f.tmp.path() / "sub");
    const std::string deeper = fs_util::to_utf8(f.tmp.path() / "sub" / "deeper");
    CHECK(platform::Shell::launched() == std::vector<std::string>{"terminal " + sub, "terminal " + deeper});
    platform::Shell::clear_launched();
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

// UIB-1, UIB-2: the Name column doubled "&" (mnemonic escaping in a view), the root label did too, and tooltips and
// the label rendered a name like "<b>x" as markup ("<img src=...>" loads a local picture).
TEST_CASE("search results, tooltips, the root label and the history show names as they are", "[search][ui]") {
    Fixture f;
#ifdef _WIN32
    // Windows names can't hold "<" or ">": entities show the same thing (rich text turns "&lt;b&gt;" into "<b>")
    const std::string folder = "Tom & &lt;b&gt;Jerry";
    const std::string name = "&lt;img src=x&gt; & &amp;y.txt";
#else
    const std::string folder = "Tom & <b>Jerry";  // no closing tags: "/" can't be in a name
    const std::string name = "<img src=x> & <i>y.txt";
#endif
    fs::create_directories(f.tmp.path() / folder);
    std::ofstream(f.tmp.path() / folder / name) << "x";
    f.window->search_history().add("a & b");

    ui::SearchWindow* w = f.window->search(f.tmp.path() / folder);
    REQUIRE(w != nullptr);
    auto* root = w->findChild<QLabel*>(QStringLiteral("search-root"));
    REQUIRE(root != nullptr);
    CHECK(root->text() == QString::fromStdString((f.tmp.path() / folder).string()));
    CHECK(root->textFormat() == Qt::PlainText);
    w->pattern_box()->showPopup();  // reads the history
    w->pattern_box()->hidePopup();
    REQUIRE(w->pattern_box()->count() >= 1);
    CHECK(w->pattern_box()->itemText(0) == QStringLiteral("a & b"));

    // from the parent, so the Folder column shows the folder's name too
    ui::SearchWindow* all = f.window->search(f.tmp.path());
    REQUIRE(all != nullptr);
    all->pattern_box()->lineEdit()->setText(QStringLiteral("*.txt"));
    QTest::keyClick(all->pattern_box()->lineEdit(), Qt::Key_Return);
    REQUIRE(wait_for([&] { return !all->running() && all->row_of(name) >= 0; }));
    const int row = all->row_of(name);
    const QString shown_name = QString::fromStdString(name);
    CHECK(all->cell_text(row, search_results::Column::Name) == shown_name);
    CHECK(all->cell_text(row, search_results::Column::Folder) == QString::fromStdString(folder));
    const QAbstractItemModel* model = all->table()->model();
    const auto tip = [&](search_results::Column c) {
        return testing::tooltip_shows(model->index(row, static_cast<int>(c)).data(Qt::ToolTipRole).toString());
    };
    CHECK(tip(search_results::Column::Name) == shown_name);
    CHECK(tip(search_results::Column::Folder) == QString::fromStdString(folder));
}
