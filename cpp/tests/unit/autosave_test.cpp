// Autosave: the timer logic (no Java test exists; the scenarios do not cover it either).
#include "core/autosave.h"

#include <atomic>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <filesystem>
#include <thread>

#include "temp_dir.h"

using namespace fileem;
using fileem::testing::TempDir;
using namespace std::chrono_literals;

namespace {
struct Fixture {
    TempDir dir;
    std::unique_ptr<Session> session = Session::load(dir / "session.properties");
    ManualTicker ticker;
    int collected = 0;
    int value = 0;
    Autosave autosave{*session,
                      [this] {
                          ++collected;
                          session->put_int("v", value);
                      },
                      ticker};
};
}  // namespace

TEST_CASE("the timer runs every two seconds while started", "[autosave]") {
    Fixture f;
    CHECK_FALSE(f.ticker.running());
    f.autosave.start();
    CHECK(f.ticker.running());
    CHECK(f.ticker.interval() == 2000ms);
    f.autosave.stop();
    CHECK_FALSE(f.ticker.running());
}

TEST_CASE("a tick collects the state and writes it in the background when it changed", "[autosave]") {
    Fixture f;
    f.autosave.start();
    f.value = 1;
    f.ticker.fire();
    CHECK(f.collected == 1);
    f.autosave.wait_for_tick_write();
    CHECK(Session::load(f.dir / "session.properties")->get_int("v", 0) == 1);

    f.ticker.fire();  // unchanged: collected, nothing to write
    CHECK(f.collected == 2);
    CHECK_FALSE(f.autosave.save_in_background().valid());
}

TEST_CASE("saveNow collects and writes at once", "[autosave]") {
    Fixture f;
    f.value = 9;
    f.autosave.save_now();
    CHECK(Session::load(f.dir / "session.properties")->get_int("v", 0) == 9);
}

TEST_CASE("the shutdown save collects on the UI thread when it answers", "[autosave]") {
    Fixture f;
    QueueDispatcher ui;
    f.value = 5;
    std::atomic<bool> done{false};
    std::thread hook([&] {
        f.autosave.save_on_shutdown(ui, 5s);
        done = true;
    });
    REQUIRE(ui.run_until([&] { return done.load(); }, 10s));
    hook.join();
    CHECK(f.collected == 1);
    CHECK(Session::load(f.dir / "session.properties")->get_int("v", 0) == 5);
}

TEST_CASE("the shutdown save still writes when the UI thread is stuck", "[autosave]") {
    TempDir dir;
    auto session = Session::load(dir / "session.properties");
    session->put_int("v", 3);  // what the last collection gathered
    ManualTicker ticker;
    Autosave autosave(*session, [] {}, ticker);
    QueueDispatcher ui;  // never run
    std::thread hook([&] { autosave.save_on_shutdown(ui, 50ms); });
    hook.join();
    CHECK(Session::load(dir / "session.properties")->get_int("v", 0) == 3);
}
