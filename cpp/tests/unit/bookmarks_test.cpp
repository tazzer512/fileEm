// Port of BookmarksTest.
#include "core/bookmarks.h"

#include <catch2/catch_test_macros.hpp>
#include <condition_variable>
#include <filesystem>
#include <mutex>
#include <string>
#include <type_traits>
#include <vector>

#include "temp_dir.h"

using namespace fileem;
using fileem::testing::TempDir;
namespace fs = std::filesystem;
using Names = std::vector<std::string>;

namespace {

struct Fixture {
    TempDir dir;
    fs::path session_file = dir / "session.properties";
    std::unique_ptr<Session> session = Session::load(session_file);
    Bookmarks b{*session};

    static Names names(const Bookmarks& bookmarks) {
        Names out;
        for (const auto& item : bookmarks.items()) {
            out.push_back(item.name);
        }
        return out;
    }
    Names names() const { return names(b); }
    // a fresh model over the file, as after a restart
    Names reloaded_names() const {
        auto s = Session::load(session_file);
        return names(Bookmarks(*s));
    }
};

}  // namespace

TEST_CASE("addUsesTheFolderNameAndIgnoresDuplicates", "[bookmarks]") {
    Fixture f;
    CHECK(f.b.add(f.dir / "Projects"));
    CHECK_FALSE(f.b.add(f.dir / "Projects"));       // same folder twice
    CHECK_FALSE(f.b.add(f.dir / "x/../Projects"));  // same folder, different spelling
    CHECK(f.names() == Names{"Projects"});
    CHECK(f.b.contains(f.dir / "./Projects"));
}

TEST_CASE("customNamesAreTrimmedAndBlankFallsBackToTheFolderName", "[bookmarks]") {
    Fixture f;
    f.b.add(f.dir / "a", "  Work  ");
    f.b.add(f.dir / "b", "   ");
    CHECK(f.names() == Names{"Work", "b"});
    f.b.rename(f.dir / "a", "Renamed");
    f.b.rename(f.dir / "b", "");
    CHECK(f.names() == Names{"Renamed", "b"});
    f.b.rename(f.dir / "unknown", "ignored");
    CHECK(f.b.items().size() == 2);
}

TEST_CASE("removeAndMove", "[bookmarks]") {
    Fixture f;
    for (const char* n : {"a", "b", "c", "d"}) {
        f.b.add(f.dir / n);
    }
    f.b.move(f.dir / "c", -1);
    CHECK(f.names() == Names{"a", "c", "b", "d"});
    f.b.move(f.dir / "a", 10);
    CHECK(f.names() == Names{"c", "b", "d", "a"});  // moves are clamped to the end
    f.b.move(f.dir / "b", -10);
    CHECK(f.names() == Names{"b", "c", "d", "a"});  // moves are clamped to the start
    f.b.remove(f.dir / "d");
    f.b.remove(f.dir / "not-there");
    CHECK(f.names() == Names{"b", "c", "a"});
}

TEST_CASE("everyChangeIsSavedImmediatelyAndRestoredInOrder", "[bookmarks]") {
    Fixture f;
    f.b.add(f.dir / "one", "First");
    f.b.add(f.dir / "two");
    f.b.move(f.dir / "two", -1);
    f.b.wait_for_save();                          // written in the background (CORE-4)
    CHECK(fs::is_regular_file(f.session_file));  // written without an explicit save

    auto s = Session::load(f.session_file);
    Bookmarks restored(*s);
    CHECK(Fixture::names(restored) == Names{"two", "First"});
    CHECK(restored.items()[0].path == f.dir / "two");

    restored.remove(f.dir / "two");
    restored.wait_for_save();
    CHECK(f.reloaded_names() == Names{"First"});
}

// CORE-4: each change wrote the session file synchronously on the UI thread. It goes to the session's background
// writer now, and the newest list is what ends up in the file.
TEST_CASE("a bookmark change is saved in the background, the newest list last", "[bookmarks]") {
    Fixture f;
    std::mutex mutex;
    std::condition_variable cv;
    bool open = false;
    f.session->set_before_background_write([&] {
        std::unique_lock lock(mutex);
        cv.wait(lock, [&] { return open; });
    });
    f.b.add(f.dir / "one");  // returns while the write is held
    f.b.add(f.dir / "two");
    CHECK_FALSE(fs::exists(f.session_file));
    {
        const std::lock_guard lock(mutex);
        open = true;
    }
    cv.notify_all();
    f.b.wait_for_save();
    CHECK(f.reloaded_names() == Names{"one", "two"});
}

TEST_CASE("brokenEntriesInTheSessionAreSkipped", "[bookmarks]") {
    TempDir dir;
    auto s = Session::load(dir / "session.properties");
    s->put_int("bookmarks.count", 4);
    s->put("bookmarks.0.path", (dir / "ok").string());
    s->put("bookmarks.1.name", "no path");
    s->put("bookmarks.2.path", (dir / "ok").string());  // duplicate
    s->put("bookmarks.3.path", std::string("\0invalid", 8));
    CHECK(Fixture::names(Bookmarks(*s)) == Names{"ok"});
}

TEST_CASE("theListIsReadOnlyFromOutside", "[bookmarks]") {
    Fixture f;
    static_assert(std::is_const_v<std::remove_reference_t<decltype(f.b.items())>>);
    CHECK(f.b.items().empty());
}

TEST_CASE("relocateFollowsRenamedFoldersAndKeepsCustomNames", "[bookmarks]") {
    Fixture f;
    f.b.add(f.dir / "old");
    f.b.add(f.dir / "old/inner", "Custom");
    f.b.add(f.dir / "other");
    f.b.relocate(f.dir / "old", f.dir / "new");
    CHECK(f.names() == Names{"new", "Custom", "other"});  // default names follow, custom names stay
    CHECK(f.b.items()[1].path == f.dir / "new/inner");
    CHECK_FALSE(f.b.contains(f.dir / "old"));
}

TEST_CASE("listeners hear about every change", "[bookmarks]") {
    Fixture f;
    int changes = 0;
    f.b.add_listener([&] { ++changes; });
    f.b.add(f.dir / "a");
    f.b.add(f.dir / "a");  // refused: no change
    f.b.rename(f.dir / "a", "x");
    f.b.remove(f.dir / "a");
    CHECK(changes == 3);
}
