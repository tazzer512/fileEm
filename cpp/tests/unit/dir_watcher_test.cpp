// Port of DirWatcherTest (real inotify / ReadDirectoryChangesW on temp folders) plus the dropped
// events, reads-are-no-changes and close rules.
#include "platform/dir_watcher.h"
#include "platform/dir_watcher_backend.h"

#include <atomic>
#include <catch2/catch_test_macros.hpp>
#include <condition_variable>
#include <fstream>
#include <future>
#include <mutex>
#include <string>
#include <thread>

#include "core/dispatcher.h"
#include "core/jobs.h"
#include "core/os.h"
#include "temp_dir.h"

using namespace fileem;
using namespace fileem::platform;
using namespace fileem::testing;
namespace fs = std::filesystem;
using namespace std::chrono_literals;

namespace {

// Short debounce: the tests wait for real OS events, not for the app's 400 ms.
struct Fixture {
    QueueDispatcher ui;
    Jobs jobs{ui};
    DirWatcher watcher{jobs, ui, 40ms};
    // quiet for `ms`: the callbacks of this time are run
    void pump(std::chrono::milliseconds ms) {
        ui.run_until([] { return false; }, ms);
    }
};

}  // namespace

TEST_CASE("notifiesOnChangesAndStopsAfterClose", "[platform][watcher]") {
    TempDir dir;
    Fixture f;
    std::atomic<int> calls{0};
    auto handle = f.watcher.watch(dir.path(), [&] { ++calls; });
    REQUIRE(handle.active());
    write_file(dir / "new.txt", "x");
    REQUIRE(f.ui.run_until([&] { return calls > 0; }, 15s));

    handle.close();
    f.pump(300ms);
    const int before = calls;
    write_file(dir / "after-close.txt", "x");
    f.pump(500ms);
    CHECK(calls == before);
}

TEST_CASE("aFolderDeletedAndCreatedAgainIsWatchedAgain", "[platform][watcher]") {
    TempDir dir;
    Fixture f;
    const fs::path sub = dir / "sub";
    fs::create_directory(sub);
    std::atomic<int> first{0};
    auto handle = f.watcher.watch(sub, [&] { ++first; });
    write_file(sub / "a.txt", "x");
    REQUIRE(f.ui.run_until([&] { return first > 0; }, 15s));
    fs::remove(sub / "a.txt");
    fs::remove(sub);
    // no waiting: the new folder is recognised by its identity, not by the old watch's end
    fs::create_directory(sub);

    std::atomic<int> again{0};
    auto second = f.watcher.watch(sub, [&] { ++again; });
    write_file(sub / "b.txt", "x");
    CHECK(f.ui.run_until([&] { return again > 0; }, 15s));
}

TEST_CASE("aFolderWatchedThroughALinkAndDirectlyReportsToBoth", "[platform][watcher]") {
    if (!os::is_posix()) {
        SKIP("symlinks");
    }
    TempDir dir;
    Fixture f;
    const fs::path real = dir / "real";
    fs::create_directory(real);
    fs::create_directory_symlink(real, dir / "link");
    std::atomic<int> via_link{0};
    std::atomic<int> direct{0};
    auto linked = f.watcher.watch(dir / "link", [&] { ++via_link; });
    auto plain = f.watcher.watch(real, [&] { ++direct; });
    CHECK(f.watcher.watched_folders() == 1);  // one OS watch for both paths
    write_file(real / "a.txt", "x");
    // regression: the OS has one watch per folder, so only the first path heard of changes
    REQUIRE(f.ui.run_until([&] { return via_link > 0 && direct > 0; }, 15s));
    f.pump(200ms);
    const int seen = direct;
    linked.close();  // closing one path's watch leaves the other one working
    write_file(real / "b.txt", "x");
    CHECK(f.ui.run_until([&] { return direct > seen; }, 15s));
}

TEST_CASE("burstsOfChangesAreDebounced", "[platform][watcher]") {
    TempDir dir;
    QueueDispatcher ui;
    Jobs jobs(ui);
    DirWatcher watcher(jobs, ui);  // the real 400 ms
    std::atomic<int> calls{0};
    auto handle = watcher.watch(dir.path(), [&] { ++calls; });
    for (int i = 0; i < 200; ++i) {
        write_file(dir / ("f" + std::to_string(i)), "x");
    }
    REQUIRE(ui.run_until([&] { return calls > 0; }, 15s));
    ui.run_until([] { return false; }, 1200ms);
    CHECK(calls <= 5);
}

TEST_CASE("readingAFileIsNotAChange", "[platform][watcher]") {
    TempDir dir;
    Fixture f;
    write_file(dir / "a.txt", "content");
    std::atomic<int> calls{0};
    auto handle = f.watcher.watch(dir.path(), [&] { ++calls; });
    f.pump(100ms);
    for (int i = 0; i < 5; ++i) {
        std::ifstream in(dir / "a.txt");
        std::string s;
        std::getline(in, s);
        std::error_code ec;
        for (const auto& e : fs::directory_iterator(dir.path(), ec)) {
            (void)e;
        }
    }
    f.pump(500ms);
    std::string log;  // what the OS reported (FSEvents' flags on macOS)
    for (const auto& e : f.watcher.events()) {
        log += e + "\n";
    }
    INFO(log);
    CHECK(calls == 0);
}

TEST_CASE("droppedEventsReportEveryWatchedFolder", "[platform][watcher]") {
    TempDir dir;
    Fixture f;
    fs::create_directory(dir / "w1");
    fs::create_directory(dir / "w2");
    std::atomic<int> one{0};
    std::atomic<int> two{0};
    auto a = f.watcher.watch(dir / "w1", [&] { ++one; });
    auto b = f.watcher.watch(dir / "w2", [&] { ++two; });
    f.watcher.report_dropped_events();
    CHECK(f.ui.run_until([&] { return one > 0 && two > 0; }, 10s));
}

TEST_CASE("aClosedWatchNeverCallsBackEvenForAQueuedChange", "[platform][watcher]") {
    TempDir dir;
    Fixture f;
    std::atomic<int> calls{0};
    auto handle = f.watcher.watch(dir.path(), [&] { ++calls; });
    f.watcher.report_dropped_events();
    // let the debounce fire and the callback queue up, but do not run it yet
    std::this_thread::sleep_for(200ms);
    handle.close();
    f.ui.run_pending();
    CHECK(calls == 0);
}

TEST_CASE("aFolderThatCannotBeWatchedGivesAnInactiveHandle", "[platform][watcher]") {
    TempDir dir;
    Fixture f;
    CHECK(!f.watcher.watch(dir / "missing", [] {}).active());
    write_file(dir / "file.txt");
    CHECK(!f.watcher.watch(dir / "file.txt", [] {}).active());
}

TEST_CASE("handlesMayOutliveTheWatcher", "[platform][watcher]") {
    TempDir dir;
    QueueDispatcher ui;
    Jobs jobs(ui);
    WatchHandle handle;
    {
        DirWatcher watcher(jobs, ui, 40ms);
        handle = watcher.watch(dir.path(), [] {});
        CHECK(handle.active());
    }
    handle.close();  // must not touch the gone watcher
}

TEST_CASE("aFolderWithAWatchedFolderInsideCanBeRenamedWhileReleased", "[platform][watcher]") {
    if (!DirWatcher::kReleaseToChange) {
        SKIP("only Windows keeps watched folders from changing");
    }
    TempDir dir;
    Fixture f;
    fs::create_directories(dir / "a" / "inner");
    auto handle = f.watcher.watch(dir / "a" / "inner", [] {});
    REQUIRE(handle.active());
    std::error_code ec;
    {
        INFO("watched " << fs::canonical(dir / "a" / "inner").string() << ", released " << fs::canonical(dir / "a").string());
        const auto released = f.watcher.release_under(dir / "a");
        CHECK(released != nullptr);
        fs::rename(dir / "a", dir / "b", ec);  // without the release, Windows refuses: the watch holds a/inner open
    }
    CHECK_FALSE(ec);
    CHECK(fs::is_directory(dir / "b" / "inner"));
}

TEST_CASE("releasedWatchesReportAgainOnceGivenBack", "[platform][watcher]") {
    if (!DirWatcher::kReleaseToChange) {
        SKIP("only Windows releases watches");
    }
    TempDir dir;
    Fixture f;
    fs::create_directory(dir / "inner");
    std::atomic<int> calls{0};
    auto handle = f.watcher.watch(dir / "inner", [&] { ++calls; });
    f.watcher.release_under(dir.path()).reset();
    // giving back reports the folder once (what happened meanwhile went unseen)
    REQUIRE(f.ui.run_until([&] { return calls > 0; }, 15s));
    f.pump(300ms);
    const int before = calls;
    write_file(dir / "inner" / "x.txt", "x");
    CHECK(f.ui.run_until([&] { return calls > before; }, 15s));  // watched again
}

TEST_CASE("releasingDoesNothingWhereWatchesDoNotBlockChanges", "[platform][watcher]") {
    if (DirWatcher::kReleaseToChange) {
        SKIP("Windows releases");
    }
    TempDir dir;
    Fixture f;
    auto handle = f.watcher.watch(dir.path(), [] {});
    CHECK(f.watcher.release_under(dir.path()) == nullptr);
    CHECK(f.watcher.watched_folders() == 1);
}

TEST_CASE("closingWatchesWhileTheirFoldersChangeNeverHangs", "[platform][watcher]") {
    // closing a watch while its OS thread reports a change once deadlocked on Windows: the close held the lock the
    // report needed while it waited for that thread
    TempDir dir;
    Fixture f;
    std::atomic<bool> stop{false};
    std::thread writer([&] {
        for (int i = 0; !stop; ++i) {
            write_file(dir / ("f" + std::to_string(i % 20) + ".txt"), std::to_string(i));
        }
    });
    for (int i = 0; i < 200; ++i) {
        auto handle = f.watcher.watch(dir.path(), [] {});
        std::this_thread::sleep_for(1ms);
        handle.close();
    }
    stop = true;
    writer.join();
    CHECK(f.watcher.watched_folders() == 0);
}

TEST_CASE("aBusyFolderIsTriedAgainBrieflyOnWindowsOnly", "[platform][watcher]") {
    int calls = 0;
    const auto ec = retry_while_busy([&] {
        ++calls;
        return calls < 3 ? std::make_error_code(std::errc::permission_denied) : std::error_code{};
    });
    if (DirWatcher::kReleaseToChange) {
        CHECK_FALSE(ec);
        CHECK(calls == 3);
    } else {
        CHECK(ec == std::errc::permission_denied);
        CHECK(calls == 1);
    }
    calls = 0;
    CHECK(retry_while_busy([&] {
              ++calls;
              return std::make_error_code(std::errc::no_such_file_or_directory);
          }) == std::errc::no_such_file_or_directory);
    CHECK(calls == 1);  // other errors are final
}

TEST_CASE("aWatchAskedForWhileItsFolderIsReleasedWaitsUntilGivenBack", "[platform][watcher]") {
    if (!DirWatcher::kReleaseToChange) {
        SKIP("only Windows releases watches");
    }
    // a tab or the tree registers on a job: one that lands during a rename must not hold the folder open again
    TempDir dir;
    Fixture f;
    fs::create_directories(dir / "a" / "inner");
    std::atomic<int> calls{0};
    WatchHandle late;
    {
        const auto released = f.watcher.release_under(dir / "a");
        late = f.watcher.watch(dir / "a" / "inner", [&] { ++calls; });
        CHECK(late.active());
        std::error_code ec;
        fs::rename(dir / "a", dir / "b", ec);  // refused if the late watch held a/inner open
        CHECK_FALSE(ec);
        fs::rename(dir / "b", dir / "a", ec);  // back: the late watch's folder exists when given back
        CHECK_FALSE(ec);
    }
    REQUIRE(f.ui.run_until([&] { return calls > 0; }, 15s));  // given back: reported once, then watched
    f.pump(300ms);
    const int before = calls;
    write_file(dir / "a" / "inner" / "x.txt", "x");
    CHECK(f.ui.run_until([&] { return calls > before; }, 15s));
}

// ---- review fixes (PLAT-2, PLAT-3) ----

namespace {

/// Holds the registrations that reach `stage` on the thread that armed it, until open() (the registration hook).
struct Stall {
    std::mutex mutex;
    std::condition_variable cv;
    bool reached = false;
    bool released = false;
    explicit Stall(std::string stage) {
        DirWatcher::set_registration_hook([this, stage = std::move(stage)](const fs::path&, const std::string& at) {
            if (at != stage || std::this_thread::get_id() != armed.load()) {
                return;
            }
            std::unique_lock lock(mutex);
            reached = true;
            cv.notify_all();
            cv.wait(lock, [&] { return released; });
        });
    }
    ~Stall() {
        open();
        DirWatcher::set_registration_hook(nullptr);
    }
    bool wait_reached() {
        std::unique_lock lock(mutex);
        return cv.wait_for(lock, 10s, [&] { return reached; });
    }
    void open() {
        {
            const std::lock_guard lock(mutex);
            released = true;
        }
        cv.notify_all();
    }
    std::atomic<std::thread::id> armed{};
};

}  // namespace

TEST_CASE("closingAWatchNeverWaitsForARegistrationStuckInTheFileSystem", "[platform][watcher]") {
    // PLAT-3: a registration on a hung mount held the lock a close on the UI thread needed
    TempDir dir;
    Fixture f;
    fs::create_directory(dir / "a");
    fs::create_directory(dir / "b");
    auto a = f.watcher.watch(dir / "a", [] {});
    REQUIRE(a.active());
    Stall stall("add");
    std::atomic<int> calls{0};
    WatchHandle b;
    std::thread registering([&] {
        stall.armed = std::this_thread::get_id();
        b = f.watcher.watch(dir / "b", [&] { ++calls; });
    });
    REQUIRE(stall.wait_reached());
    auto closing = std::async(std::launch::async, [&] { a.close(); });
    const bool prompt = closing.wait_for(2s) == std::future_status::ready;
    stall.open();
    closing.wait();
    registering.join();
    CHECK(prompt);
    REQUIRE(b.active());  // the stalled registration still ends well
    write_file(dir / "b" / "x.txt", "x");
    CHECK(f.ui.run_until([&] { return calls > 0; }, 15s));
}

TEST_CASE("aRegistrationWhoseOsWatchWasClosedMeanwhileWatchesAgain", "[platform][watcher]") {
    // PLAT-3: with the file-system calls outside the lock, the OS can hand a registration the watch another path's
    // close is removing (one OS watch per folder); it must notice and add it again
    TempDir dir;
    Fixture f;
    fs::create_directory(dir / "d");
    Stall stall("added");
    std::atomic<int> calls{0};
    WatchHandle late;
    std::thread registering([&] {
        stall.armed = std::this_thread::get_id();
        late = f.watcher.watch(dir / "d", [&] { ++calls; });
    });
    REQUIRE(stall.wait_reached());  // it has its OS watch, not yet recorded
    {
        auto early = f.watcher.watch(dir / "d", [] {});  // the same OS watch, recorded first
        REQUIRE(early.active());
    }  // closed: the OS watch goes (nothing recorded uses it)
    stall.open();
    registering.join();
    REQUIRE(late.active());
    write_file(dir / "d" / "x.txt", "x");
    CHECK(f.ui.run_until([&] { return calls > 0; }, 15s));
}

TEST_CASE("aRegistrarOutlivesItsWatcher", "[platform][watcher]") {
    // PLAT-2: jobs keep a registrar, never the watcher; at exit the watcher goes before the jobs end
    TempDir dir;
    QueueDispatcher ui;
    Jobs jobs(ui);
    auto watcher = std::make_unique<DirWatcher>(jobs, ui, 40ms);
    const WatchRegistrar registrar = watcher->registrar();
    CHECK(registrar.alive());
    CHECK(registrar.watch(dir.path(), [] {}).active());
    watcher.reset();
    CHECK_FALSE(registrar.alive());
    CHECK_FALSE(registrar.watch(dir.path(), [] {}).active());
}

TEST_CASE("aRegistrationUnderWayWhenTheWatcherIsDestroyedEndsSafely", "[platform][watcher]") {
    TempDir dir;
    QueueDispatcher ui;
    Jobs jobs(ui);
    auto watcher = std::make_unique<DirWatcher>(jobs, ui, 40ms);
    const WatchRegistrar registrar = watcher->registrar();
    Stall stall("add");
    WatchHandle handle;
    std::thread registering([&] {
        stall.armed = std::this_thread::get_id();
        handle = registrar.watch(dir.path(), [] {});
    });
    REQUIRE(stall.wait_reached());
    watcher.reset();
    stall.open();
    registering.join();
    handle.close();  // the last reference to the watcher's state goes here (ASan: nothing touched after its end)
}

TEST_CASE("fseventsCountOnlyTheFolderAndItsDirectChildren", "[platform][watcher]") {
    // FSEvents (macOS) reports a whole tree; a watch is about one folder, like inotify's
    using fileem::platform::fsevent_concerns;
    using fileem::platform::fsevent_is_folder;
    CHECK(fsevent_concerns("/Users/u/dir", "/Users/u/dir"));
    CHECK(fsevent_concerns("/Users/u/dir", "/Users/u/dir/"));
    CHECK(fsevent_concerns("/Users/u/dir", "/Users/u/dir/a.txt"));
    CHECK(fsevent_concerns("/Users/u/dir/", "/Users/u/dir/sub/"));
    CHECK(!fsevent_concerns("/Users/u/dir", "/Users/u/dir/sub/deeper.txt"));
    CHECK(!fsevent_concerns("/Users/u/dir", "/Users/u/dirt/a.txt"));
    CHECK(!fsevent_concerns("/Users/u/dir", "/Users/u"));
    CHECK(fsevent_concerns("/", "/a.txt"));
    CHECK(!fsevent_concerns("/", "/a/b.txt"));
    CHECK(fsevent_is_folder("/Users/u/dir", "/Users/u/dir/"));
    CHECK(!fsevent_is_folder("/Users/u/dir", "/Users/u/dir/a"));
}
