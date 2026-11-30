#pragma once
// Background work with results delivered on the UI thread (port of util/Bg). One std::jthread per
// I/O job, so a hung network mount never delays another job; one dedicated thread per file
// operation. Cancelling (stop_token) drops the result: a cancelled job never calls back.

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <exception>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <type_traits>
#include <vector>

#include "core/dispatcher.h"

namespace fileem {

/// Thrown by check_cancelled; the job swallows it (Java: CancellationException).
struct Cancelled {};

/// Throws Cancelled when the job was cancelled: call it in long loops (Bg.checkInterrupted).
inline void check_cancelled(const std::stop_token& token) {
    if (token.stop_requested()) {
        throw Cancelled{};
    }
}

/// A started job: cancel it, ask whether it ended, wait for it. Copies share the job.
class JobHandle {
public:
    JobHandle() = default;

    /// Asks the job to stop and drops its callbacks, also ones already queued but not yet run.
    void cancel();
    bool cancelled() const;
    /// True once the job's function returned (callbacks may still be queued).
    bool finished() const;
    /// Waits for the job's function to return; false when `timeout` passes first.
    bool wait(std::chrono::milliseconds timeout) const;

private:
    friend class Jobs;
    struct State {
        std::stop_source source;
        std::mutex mutex;
        std::condition_variable done;
        bool finished = false;
    };
    explicit JobHandle(std::shared_ptr<State> state) : state_(std::move(state)) {}
    std::shared_ptr<State> state_;
};

/// A counter that makes stale async results recognisable: take `next()` when starting a load, and
/// ignore a result whose number is no longer `current()` (Java's loadGeneration / revealToken).
class Generation {
public:
    std::uint64_t next() { return ++value_; }
    std::uint64_t current() const { return value_.load(); }
    bool is_current(std::uint64_t generation) const { return generation == value_.load(); }

private:
    std::atomic<std::uint64_t> value_{0};
};

/// A dispatcher that forwards to another one until it is closed, then drops what is posted. Jobs
/// hands it to work functions: an I/O job left behind at exit may still post after the window's
/// dispatcher is gone.
class GuardedDispatcher final : public Dispatcher {
public:
    explicit GuardedDispatcher(Dispatcher& target) : target_(&target) {}
    void post(std::function<void()> task) override;
    bool is_ui_thread() const override;
    /// From now on posts go nowhere (waits for a post under way).
    void close();

private:
    mutable std::mutex mutex_;
    Dispatcher* target_;
};

class Jobs {
public:
    enum class Kind { None, Io, Operation };

    /// How long the destructor waits for cancelled I/O jobs before leaving them behind.
    static constexpr std::chrono::milliseconds kIoExitWait{2000};

    /// Results are posted to `dispatcher`, which must outlive the Jobs object (jobs left behind at
    /// exit reach it only through dispatcher(), which is closed by then).
    explicit Jobs(Dispatcher& dispatcher) : link_(std::make_shared<GuardedDispatcher>(dispatcher)) {}
    /// Cancels every running job. Operations are joined (the window decides beforehand whether to
    /// abandon them, see MainWindow::operations_abandoned). I/O jobs get `io_exit_wait` together,
    /// then the ones still stuck (a dead network mount) are detached: their threads hold only shared
    /// state, never `this`, and post nothing any more.
    ~Jobs();
    Jobs(const Jobs&) = delete;
    Jobs& operator=(const Jobs&) = delete;

    /// Runs `work(stop_token)` on its own thread; `on_success(result)` (or `on_success()` for void
    /// work) follows on the UI thread. An exception from the work goes to `on_error(message)`;
    /// `on_error` may be nullptr. Cancelled jobs (Cancelled thrown, or cancel() called) get neither.
    template <class Work, class OnSuccess, class OnError = std::nullptr_t>
    JobHandle io(Work work, OnSuccess on_success, OnError on_error = nullptr) {
        using Result = std::invoke_result_t<Work&, std::stop_token>;
        auto state = std::make_shared<JobHandle::State>();
        auto body = [dispatcher = link_, state, work = std::move(work), on_success = std::move(on_success),
                     on_error = std::move(on_error)](std::stop_token token) mutable {
            static_cast<void>(on_error);  // unused when OnError is nullptr_t (clang -Wunused-lambda-capture)
            const auto deliver = [&](std::function<void()> callback) {
                if (!token.stop_requested()) {
                    dispatcher->post([state, callback = std::move(callback)] {
                        if (!state->source.stop_requested()) {
                            callback();
                        }
                    });
                }
            };
            try {
                if constexpr (std::is_void_v<Result>) {
                    work(token);
                    deliver([on_success] { on_success(); });
                } else {
                    auto result = std::make_shared<Result>(work(token));
                    deliver([on_success, result] { on_success(std::move(*result)); });
                }
            } catch (const Cancelled&) {
                // cancelled: nobody wants the result
            } catch ([[maybe_unused]] const std::exception& e) {  // unused without an error callback (MSVC C4101)
                if constexpr (!std::is_null_pointer_v<OnError>) {
                    deliver([on_error, message = std::string(e.what())] { on_error(message); });
                }
            } catch (...) {
                if constexpr (!std::is_null_pointer_v<OnError>) {
                    deliver([on_error] { on_error("unknown error"); });
                }
            }
        };
        return launch(Kind::Io, std::move(state), std::move(body));
    }

    /// Runs a long operation on its own thread (copy, move, delete ...). All run in parallel; the
    /// work reports through its own channels. An exception escaping the work is dropped.
    template <class Work>
    JobHandle operation(Work work) {
        auto state = std::make_shared<JobHandle::State>();
        auto body = [work = std::move(work)](std::stop_token token) mutable {
            try {
                work(token);
            } catch (...) {
                // the operation reports its own failures
            }
        };
        return launch(Kind::Operation, std::move(state), std::move(body));
    }

    /// What kind of job thread the caller is (None on any other thread).
    static Kind current_kind();

    /// The dispatcher for work functions that post on their own (progress, streamed results): it
    /// stops forwarding when this Jobs object ends, so a job left behind never reaches a dead window.
    std::shared_ptr<Dispatcher> dispatcher() const { return link_; }

    /// Tests: how long the destructor waits for I/O jobs.
    void set_io_exit_wait(std::chrono::milliseconds wait) { io_exit_wait_ = wait; }

private:
    template <class Body>
    JobHandle launch(Kind kind, std::shared_ptr<JobHandle::State> state, Body body) {
        reap();
        auto entry = std::make_unique<Entry>();
        entry->kind = kind;
        entry->state = state;
        // A plain std::thread over the handle's own stop_source: the source exists before the thread
        // starts, so the posted callbacks can read it without a race.
        entry->thread = std::thread([kind, state, body = std::move(body)]() mutable {
            set_current_kind(kind);
            body(state->source.get_token());
            {
                const std::lock_guard lock(state->mutex);
                state->finished = true;
            }
            state->done.notify_all();
        });
        JobHandle handle(state);
        {
            const std::lock_guard lock(mutex_);
            entries_.push_back(std::move(entry));
        }
        return handle;
    }

    struct Entry {
        Kind kind = Kind::Io;
        std::shared_ptr<JobHandle::State> state;
        std::thread thread;
    };

    static void set_current_kind(Kind kind);
    /// Joins and forgets the threads whose job ended.
    void reap();

    std::shared_ptr<GuardedDispatcher> link_;
    std::chrono::milliseconds io_exit_wait_ = kIoExitWait;
    std::mutex mutex_;
    std::vector<std::unique_ptr<Entry>> entries_;
};

}  // namespace fileem
