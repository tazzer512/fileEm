// Steps of spec/features/core/background_jobs.feature (port of BgTest).
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <filesystem>
#include <mutex>
#include <set>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include "core/dispatcher.h"
#include "core/jobs.h"
#include "steps.h"
#include "world.h"

namespace {

using fileem::Jobs;
using fileem::QueueDispatcher;
using fileem::bdd::StepArgs;
using fileem::bdd::World;
using namespace std::chrono_literals;

void expect(bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

// Blocks callers until opened or until their stop_token fires.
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

// The scenario's thread is the UI thread (the dispatcher's queue is run by the waiting steps).
// Members die in reverse order: Jobs first (it stops and joins every job), then what they use.
struct State {
    QueueDispatcher ui;
    Gate gate;

    // "an I/O job runs"
    std::atomic<bool> worked_off_ui{false};
    bool callback_called = false;
    bool callback_on_ui = false;

    // blocked jobs and the one that lists a folder
    std::vector<fileem::JobHandle> blocked;
    std::string listed;

    // the cancellable job
    std::atomic<bool> running{false};
    std::atomic<bool> stopped{false};
    std::atomic<bool> called_back{false};
    fileem::JobHandle loop_job;

    // operations
    std::mutex mutex;
    std::condition_variable all_started;
    int started = 0;
    int expected = 0;
    std::vector<fileem::JobHandle> ops;
    std::mutex threads_mutex;
    std::set<std::thread::id> op_threads;
    std::atomic<int> dedicated{0};

    Jobs jobs{ui};

    ~State() { gate.open(); }
};

State& state(World& w) {
    return w.state<State>();
}

const fileem::bdd::Step io_runs("an I/O job runs", [](World& w, const StepArgs&) {
    State& s = state(w);
    s.jobs.io(
        [&s](std::stop_token) {
            s.worked_off_ui = !s.ui.is_ui_thread() && Jobs::current_kind() == Jobs::Kind::Io;
            return 1;
        },
        [&s](int) {
            s.callback_on_ui = s.ui.is_ui_thread();
            s.callback_called = true;
        });
});

const fileem::bdd::Step ran_in_background("its work ran on a background thread", [](World& w, const StepArgs&) {
    State& s = state(w);
    expect(s.ui.run_until([&] { return s.callback_called; }, 10s), "the job's result never arrived");
    expect(s.worked_off_ui, "the work ran on the UI thread or on a thread that is not a job thread");
});

const fileem::bdd::Step callback_on_ui("its result callback ran on the UI thread", [](World& w, const StepArgs&) {
    State& s = state(w);
    expect(s.ui.run_until([&] { return s.callback_called; }, 10s), "the job's result never arrived");
    expect(s.callback_on_ui, "the callback did not run on the UI thread");
});

const fileem::bdd::Step blocked_jobs("{int} I/O jobs that block until released", [](World& w, const StepArgs& a) {
    State& s = state(w);
    for (long i = 0; i < a.integer(0); ++i) {
        s.blocked.push_back(s.jobs.io(
            [&s](std::stop_token token) {
                s.gate.wait(token);
                return 0;
            },
            [](int) {}));
    }
});

const fileem::bdd::Step lists_folder("another I/O job lists a folder", [](World& w, const StepArgs&) {
    State& s = state(w);
    const std::filesystem::path folder = w.tmp();
    s.jobs.io(
        [folder](std::stop_token) {
            std::error_code ec;
            std::filesystem::directory_iterator it(folder, ec);
            (void)it;
            return std::string("listed");
        },
        [&s](std::string result) { s.listed = std::move(result); });
});

const fileem::bdd::Step result_arrives("its result {string} arrives within {int} s", [](World& w, const StepArgs& a) {
    State& s = state(w);
    const bool arrived = s.ui.run_until([&] { return !s.listed.empty(); }, std::chrono::seconds(a.integer(1)));
    expect(arrived, "no result within " + std::to_string(a.integer(1)) + " s");
    expect(s.listed == a.str(0), "got \"" + s.listed + "\"");
});

const fileem::bdd::Step released_afterwards("the blocked jobs are released afterwards", [](World& w, const StepArgs&) {
    State& s = state(w);
    s.gate.open();
    for (auto& job : s.blocked) {
        expect(job.wait(10s), "a blocked job did not finish after the release");
    }
});

const fileem::bdd::Step loop_job("an I/O job that loops checking for cancellation", [](World& w, const StepArgs&) {
    State& s = state(w);
    s.loop_job = s.jobs.io(
        [&s](std::stop_token token) -> int {
            s.running = true;
            try {
                for (;;) {
                    fileem::check_cancelled(token);  // what a long listing does between entries
                    std::this_thread::yield();
                }
            } catch (...) {
                s.stopped = true;
                throw;
            }
        },
        [&s](int) { s.called_back = true; }, [&s](const std::string&) { s.called_back = true; });
});

const fileem::bdd::Step cancel_it("I cancel it while it runs", [](World& w, const StepArgs&) {
    State& s = state(w);
    expect(s.ui.run_until([&] { return s.running.load(); }, 10s), "the job never started");
    s.loop_job.cancel();
});

const fileem::bdd::Step notices("the job notices the cancel and stops", [](World& w, const StepArgs&) {
    State& s = state(w);
    expect(s.loop_job.wait(10s), "the job did not stop");
    expect(s.stopped, "the job ended without noticing the cancel");
});

const fileem::bdd::Step no_callbacks("neither its success nor its error callback runs", [](World& w, const StepArgs&) {
    State& s = state(w);
    s.ui.run_pending();
    expect(!s.called_back, "a callback ran for a cancelled job");
});

const fileem::bdd::Step operations_start(
    "{int} operations start that each wait for all the others to start", [](World& w, const StepArgs& a) {
        State& s = state(w);
        s.expected = static_cast<int>(a.integer(0));
        for (int i = 0; i < s.expected; ++i) {
            s.ops.push_back(s.jobs.operation([&s](std::stop_token) {
                if (Jobs::current_kind() == Jobs::Kind::Operation && !s.ui.is_ui_thread()) {
                    ++s.dedicated;
                }
                {
                    const std::lock_guard lock(s.threads_mutex);
                    s.op_threads.insert(std::this_thread::get_id());
                }
                std::unique_lock lock(s.mutex);
                ++s.started;
                s.all_started.notify_all();
                // only passes when all of them run at once
                s.all_started.wait_for(lock, 10s, [&s] { return s.started == s.expected; });
            }));
        }
    });

const fileem::bdd::Step all_started("all of them start within {int} s", [](World& w, const StepArgs& a) {
    State& s = state(w);
    std::unique_lock lock(s.mutex);
    const bool ok = s.all_started.wait_for(lock, std::chrono::seconds(a.integer(0)),
                                           [&s] { return s.started == s.expected; });
    expect(ok, "only " + std::to_string(s.started) + " of " + std::to_string(s.expected) + " operations started");
});

const fileem::bdd::Step dedicated_threads(
    "each ran on a dedicated thread, not a pooled job thread", [](World& w, const StepArgs&) {
        State& s = state(w);
        for (auto& op : s.ops) {
            expect(op.wait(10s), "an operation did not finish");
        }
        const std::lock_guard lock(s.threads_mutex);
        expect(static_cast<int>(s.op_threads.size()) == s.expected, "operations shared threads");
        expect(s.dedicated == s.expected, "an operation did not run on an operation thread");
    });

}  // namespace
