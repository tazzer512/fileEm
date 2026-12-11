// Background jobs (the threading guarantees the UI relies on: parallel, never blocked behind other
// work, cancellable), plus the generation helper and the error path.
#include "core/jobs.h"

#include <atomic>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <future>
#include <memory>
#include <condition_variable>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "core/dispatcher.h"

using namespace fileem;
using namespace std::chrono_literals;

namespace {

// Blocks callers until opened (or until their stop_token fires).
class Gate {
public:
    void wait(const std::stop_token& token) {
        std::unique_lock lock(mutex_);
        cv_.wait(lock, token, [this] { return open_; });
    }
    void open() {
        {
            const std::lock_guard lock(mutex_);
            open_ = true;
        }
        cv_.notify_all();
    }

private:
    std::mutex mutex_;
    std::condition_variable_any cv_;
    bool open_ = false;
};

}  // namespace

TEST_CASE("ioWorkRunsOnABackgroundThreadAndItsResultArrivesOnTheUiThread", "[bg]") {
    QueueDispatcher ui;
    Jobs jobs(ui);
    std::atomic<bool> worked_off_ui{false};
    bool on_ui = false;
    bool called = false;
    jobs.io(
        [&](std::stop_token) {
            worked_off_ui = !ui.is_ui_thread() && Jobs::current_kind() == Jobs::Kind::Io;
            return 7;
        },
        [&](int value) {
            called = value == 7;
            on_ui = ui.is_ui_thread();
        });
    REQUIRE(ui.run_until([&] { return called; }, 10s));
    CHECK(worked_off_ui);
    CHECK(on_ui);
    CHECK(Jobs::current_kind() == Jobs::Kind::None);
}

// A thousand stuck listings (a dead network share, say) must not delay the next folder.
TEST_CASE("blockedIoJobsNeverDelayANewOne", "[bg]") {
    QueueDispatcher ui;
    Jobs jobs(ui);
    // shared: the woken jobs still lock its mutex after the test body ends (macOS reports a destroyed one)
    const auto stuck = std::make_shared<Gate>();
    std::vector<JobHandle> blocked;
    for (int i = 0; i < 1000; ++i) {
        blocked.push_back(jobs.io(
            [stuck](std::stop_token token) {
                stuck->wait(token);
                return 0;
            },
            [](int) {}));
    }
    std::string next;
    jobs.io([](std::stop_token) { return std::string("listed"); }, [&](std::string s) { next = std::move(s); });
    const bool arrived = ui.run_until([&] { return !next.empty(); }, 5s);
    stuck->open();
    for (auto& job : blocked) {
        job.cancel();
    }
    REQUIRE(arrived);
    CHECK(next == "listed");
}

TEST_CASE("cancellingAJobStopsItAndDropsItsResult", "[bg]") {
    QueueDispatcher ui;
    Jobs jobs(ui);
    std::atomic<bool> running{false};
    std::atomic<bool> stopped{false};
    std::atomic<bool> called_back{false};
    auto job = jobs.io(
        [&](std::stop_token token) -> int {
            running = true;
            try {
                for (;;) {
                    check_cancelled(token);  // what a long listing does between entries
                    std::this_thread::yield();
                }
            } catch (...) {
                stopped = true;
                throw;
            }
        },
        [&](int) { called_back = true; }, [&](const std::string&) { called_back = true; });
    REQUIRE(ui.run_until([&] { return running.load(); }, 10s));
    job.cancel();
    REQUIRE(job.wait(10s));  // the work noticed the cancel and stopped
    CHECK(stopped);
    ui.run_pending();
    CHECK_FALSE(called_back);
}

// Starting an operation never waits for, pauses or stops one that is already running.
TEST_CASE("operationsRunInParallelOnTheirOwnThreads", "[bg]") {
    constexpr int count = 4;
    QueueDispatcher ui;
    Jobs jobs(ui);
    std::mutex mutex;
    std::condition_variable all_started;
    int started = 0;
    std::atomic<int> dedicated{0};
    std::vector<JobHandle> ops;
    for (int i = 0; i < count; ++i) {
        ops.push_back(jobs.operation([&](std::stop_token) {
            if (Jobs::current_kind() == Jobs::Kind::Operation && !ui.is_ui_thread()) {
                ++dedicated;
            }
            std::unique_lock lock(mutex);
            ++started;
            all_started.notify_all();
            // only passes when all of them run at once
            all_started.wait_for(lock, 10s, [&] { return started == count; });
        }));
    }
    for (auto& op : ops) {
        REQUIRE(op.wait(15s));
    }
    CHECK(started == count);
    CHECK(dedicated == count);
}

TEST_CASE("a failing job reports its message on the UI thread, a cancelled one does not", "[bg]") {
    QueueDispatcher ui;
    Jobs jobs(ui);
    std::string message;
    jobs.io([](std::stop_token) -> int { throw std::runtime_error("boom"); }, [](int) {},
            [&](const std::string& m) { message = m; });
    REQUIRE(ui.run_until([&] { return !message.empty(); }, 10s));
    CHECK(message == "boom");

    // void work, without an error callback
    bool done = false;
    jobs.io([](std::stop_token) { throw std::runtime_error("ignored"); }, [&] { done = true; });
    auto after = jobs.io([](std::stop_token) {}, [&] { done = true; });
    REQUIRE(after.wait(10s));
    ui.run_pending();
    CHECK(done);  // only the second job's callback
}

TEST_CASE("a result still queued when the job is cancelled is dropped", "[bg]") {
    QueueDispatcher ui;
    Jobs jobs(ui);
    bool called = false;
    auto job = jobs.io([](std::stop_token) { return 1; }, [&](int) { called = true; });
    REQUIRE(job.wait(10s));  // finished, its callback is queued but not run
    job.cancel();
    ui.run_pending();
    CHECK_FALSE(called);
}

TEST_CASE("the generation helper recognises stale results", "[bg]") {
    Generation generation;
    const auto first = generation.next();
    CHECK(generation.is_current(first));
    const auto second = generation.next();
    CHECK_FALSE(generation.is_current(first));
    CHECK(generation.is_current(second));
    CHECK(second == generation.current());
}

TEST_CASE("destroying Jobs cancels and joins running jobs", "[bg]") {
    QueueDispatcher ui;
    std::atomic<bool> running{false};
    std::atomic<bool> ended{false};
    {
        Jobs jobs(ui);
        jobs.io(
            [&](std::stop_token token) {
                running = true;
                Gate never;
                never.wait(token);
                ended = true;
                return 0;
            },
            [](int) {});
        REQUIRE(ui.run_until([&] { return running.load(); }, 10s));
    }
    CHECK(ended);
}

namespace {

// Blocks until opened, ignoring stop requests (a read stuck in the kernel on a dead mount).
class Latch {
public:
    void wait() {
        std::unique_lock lock(mutex_);
        cv_.wait(lock, [this] { return open_; });
    }
    void open() {
        {
            const std::lock_guard lock(mutex_);
            open_ = true;
        }
        cv_.notify_all();
    }

private:
    std::mutex mutex_;
    std::condition_variable cv_;
    bool open_ = false;
};

}  // namespace

// CORE-1: a listing stuck on a dead network mount used to keep the process alive forever after the
// window closed, because ~Jobs joined it. The job left behind posts nothing to the dead dispatcher.
TEST_CASE("destroying Jobs leaves an I/O job stuck in the kernel behind after a bounded wait", "[bg]") {
    auto ui = std::make_unique<QueueDispatcher>();
    auto jobs = std::make_unique<Jobs>(*ui);
    jobs->set_io_exit_wait(200ms);
    Latch kernel;
    std::atomic<bool> running{false};
    std::atomic<bool> callback{false};
    const std::shared_ptr<Dispatcher> progress = jobs->dispatcher();
    const JobHandle stuck = jobs->io(
        [&, progress](std::stop_token) {
            running = true;
            kernel.wait();
            progress->post([&] { callback = true; });  // like the search's streamed results
            return 0;
        },
        [&](int) { callback = true; });
    REQUIRE(ui->run_until([&] { return running.load(); }, 10s));

    const auto start = std::chrono::steady_clock::now();
    auto destroyer = std::async(std::launch::async, [&] { jobs.reset(); });
    const bool returned = destroyer.wait_for(5s) == std::future_status::ready;
    if (!returned) {
        kernel.open();  // let the joined thread go, or the test itself never ends
    }
    destroyer.wait();
    REQUIRE(returned);
    CHECK(std::chrono::steady_clock::now() - start < 3s);

    ui.reset();  // the window's dispatcher is gone before the read comes back
    kernel.open();
    REQUIRE(stuck.wait(10s));
    CHECK_FALSE(callback);
}
