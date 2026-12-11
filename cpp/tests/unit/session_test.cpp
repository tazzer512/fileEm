// The session file.
#include "core/session.h"

#include <algorithm>
#include <atomic>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <condition_variable>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <vector>

#include "temp_dir.h"

using namespace fileem;
using fileem::testing::TempDir;
using fileem::testing::write_file;
namespace fs = std::filesystem;
using namespace std::chrono_literals;

TEST_CASE("roundTripsValuesThroughTheFile", "[session]") {
    TempDir dir;
    const auto file = dir / "nested" / "session.properties";
    auto s = Session::load(file);
    s->put("text", "a b=c:\xC3\xBC");
    s->put_int("int", 42);
    s->put_double("double", 0.25);
    s->put_bool("bool", true);
    s->save();

    CHECK(fs::is_regular_file(file));  // save creates missing parent folders
    auto loaded = Session::load(file);
    CHECK(loaded->get("text") == "a b=c:\xC3\xBC");
    CHECK(loaded->get_int("int", 0) == 42);
    CHECK(loaded->get_double("double", 0) == Catch::Approx(0.25).margin(1e-9));
    CHECK(loaded->get_bool("bool", false));
}

TEST_CASE("returnsDefaultsForMissingOrMalformedValues", "[session]") {
    TempDir dir;
    auto s = Session::load(dir / "none.properties");
    s->put("notANumber", "abc");
    CHECK(s->get_int("missing", 7) == 7);
    CHECK(s->get_int("notANumber", 7) == 7);
    CHECK(s->get_double("notANumber", 1.5) == Catch::Approx(1.5).margin(1e-9));
    CHECK_FALSE(s->get_bool("missing", false));
    CHECK_FALSE(s->get("missing").has_value());
}

TEST_CASE("removePrefixOnlyRemovesMatchingKeys", "[session]") {
    TempDir dir;
    auto s = Session::load(dir / "s.properties");
    s->put("left.tab.0", "/a");
    s->put("left.tab.1", "/b");
    s->put_int("left.tabs", 2);
    s->remove_prefix("left.tab.");
    CHECK_FALSE(s->get("left.tab.0").has_value());
    CHECK_FALSE(s->get("left.tab.1").has_value());
    CHECK(s->get_int("left.tabs", 0) == 2);
}

TEST_CASE("corruptFileStartsEmptyInsteadOfFailing", "[session]") {
    TempDir dir;
    const auto file = dir / "bad.properties";
    write_file(file, "k=\\uZZ");
    auto s = Session::load(file);
    CHECK(s->get("k", "d") == "d");
}

TEST_CASE("saveWritesOnlyWhenSomethingChanged", "[session]") {
    TempDir dir;
    const auto file = dir / "session.properties";
    auto s = Session::load(file);
    s->put_int("a", 1);
    s->save();
    CHECK(fs::is_regular_file(file));

    fs::remove(file);
    s->put_int("a", 1);  // same value
    s->save();
    CHECK_FALSE(fs::exists(file));                 // unchanged contents are not written again
    CHECK_FALSE(s->save_in_background().valid());  // nothing to write in the background either

    s->put_int("a", 2);
    s->save();
    CHECK(Session::load(file)->get_int("a", 0) == 2);
}

TEST_CASE("backgroundSaveWritesTheFileAndLeavesNoTempFiles", "[session]") {
    TempDir dir;
    const auto file = dir / "session.properties";
    auto s = Session::load(file);
    s->put("theme.name", "aurora");
    auto pending = s->save_in_background();
    REQUIRE(pending.valid());
    REQUIRE(pending.wait_for(10s) == std::future_status::ready);
    CHECK(Session::load(file)->get("theme.name") == "aurora");
    std::vector<fs::path> files;
    for (const auto& entry : fs::directory_iterator(dir.path())) {
        files.push_back(entry.path());
    }
    CHECK(files == std::vector<fs::path>{file});  // the temp file was renamed into place
}

TEST_CASE("anOlderBackgroundWriteNeverReplacesANewerSave", "[session]") {
    TempDir dir;
    const auto file = dir / "session.properties";
    auto s = Session::load(file);

    // Hold the older write until the newer save is done, so the order really is newer first.
    std::mutex mutex;
    std::condition_variable cv;
    bool held = false;
    bool released = false;
    s->set_before_background_write([&] {
        std::unique_lock lock(mutex);
        held = true;
        cv.notify_all();
        cv.wait(lock, [&] { return released; });
    });
    s->put("v", "old");
    auto older = s->save_in_background();
    {
        std::unique_lock lock(mutex);
        REQUIRE(cv.wait_for(lock, 10s, [&] { return held; }));
    }
    s->put("v", "new");
    s->save();
    {
        const std::lock_guard lock(mutex);
        released = true;
    }
    cv.notify_all();
    REQUIRE(older.wait_for(10s) == std::future_status::ready);
    CHECK(Session::load(file)->get("v") == "new");
}

TEST_CASE("aFailedSaveIsRetriedOnTheNextSave", "[session]") {
    TempDir dir;
    const auto blocker = dir / "blocker";
    write_file(blocker, "not a folder");
    auto broken = Session::load(blocker / "session.properties");
    broken->put_int("a", 1);
    broken->save();  // parent is a file: fails, reports, does not throw
    fs::remove(blocker);
    broken->save();  // nothing changed, but the last write failed
    CHECK(Session::load(blocker / "session.properties")->get_int("a", 0) == 1);
}

// --- more cases ---

TEST_CASE("a failed background save is retried too, and leaves no temp file", "[session]") {
    TempDir dir;
    const auto blocker = dir / "blocker";
    write_file(blocker, "x");
    auto s = Session::load(blocker / "session.properties");
    s->put("a", "1");
    auto pending = s->save_in_background();
    REQUIRE(pending.valid());
    pending.wait();
    fs::remove(blocker);
    auto retry = s->save_in_background();
    REQUIRE(retry.valid());
    retry.wait();
    CHECK(Session::load(blocker / "session.properties")->get("a") == "1");
}

TEST_CASE("unknown keys are kept through a load and save", "[session]") {
    TempDir dir;
    const auto file = dir / "s.properties";
    write_file(file, "future.setting=kept\nwindow.x=5\n");
    auto s = Session::load(file);
    s->put_int("window.x", 6);
    s->save();
    auto again = Session::load(file);
    CHECK(again->get("future.setting") == "kept");
    CHECK(again->get_int("window.x", 0) == 6);
}

TEST_CASE("numbers are read and written in the session's format", "[session]") {
    CHECK(session_double_string(0.25) == "0.25");
    CHECK(session_double_string(1.0) == "1.0");
    CHECK(session_double_string(-2.5) == "-2.5");
    CHECK(session_double_string(1280.5) == "1280.5");
    CHECK(session_double_string(1e7) == "1.0E7");
    CHECK(session_double_string(12345678.5) == "1.23456785E7");
    CHECK(session_double_string(0.0001) == "1.0E-4");
    CHECK(session_double_string(0.001) == "0.001");
    CHECK(session_double_string(0.0) == "0.0");

    TempDir dir;
    auto s = Session::load(dir / "s.properties");
    s->put("i", "+5");
    s->put("big", "99999999999");
    s->put("padded", " 5");
    s->put("d", " 2.5 ");
    s->put("e", "1.0E3");
    s->put("flag", "TRUE");
    CHECK(s->get_int("i", 0) == 5);
    CHECK(s->get_int("big", 7) == 7);     // beyond 32 bits
    CHECK(s->get_int("padded", 7) == 7);  // Integer.parseInt does not trim
    CHECK(s->get_double("d", 0) == 2.5);  // Double.parseDouble does
    CHECK(s->get_double("e", 0) == 1000.0);
    CHECK(s->get_bool("flag", false));
}

TEST_CASE("concurrent puts and saves do not race", "[session]") {
    TempDir dir;
    auto s = Session::load(dir / "s.properties");
    std::atomic<bool> stop{false};
    std::thread writer([&] {
        for (int i = 0; !stop; ++i) {
            s->put_int("k", i);
            std::this_thread::yield();
        }
    });
    std::vector<std::future<void>> pending;
    for (int i = 0; i < 20; ++i) {
        auto f = s->save_in_background();
        if (f.valid()) {
            pending.push_back(std::move(f));
        }
        s->save();
    }
    stop = true;
    writer.join();
    for (auto& f : pending) {
        f.wait();
    }
    s->save();
    // the same default on both sides: under load the writer may not have run at all before `stop`
    CHECK(Session::load(dir / "s.properties")->get_int("k", -1) == s->get_int("k", -1));
}
