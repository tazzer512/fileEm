#pragma once
// Posting work to the UI thread. Core code (jobs, autosave) only knows this interface; the Qt
// implementation (queued invokeMethod) comes with platform/ui, tests use QueueDispatcher.

#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <deque>
#include <functional>
#include <mutex>
#include <thread>

namespace fileem {

class Dispatcher {
public:
    virtual ~Dispatcher() = default;
    /// Queues `task` to run later on the UI thread. Callable from any thread.
    virtual void post(std::function<void()> task) = 0;
    /// Whether the calling thread is the UI thread.
    virtual bool is_ui_thread() const = 0;
};

/// A dispatcher with an explicit queue: the thread that creates it is the "UI thread" and runs the
/// posted tasks itself with run_pending / run_until (used by the tests and headless tools).
class QueueDispatcher final : public Dispatcher {
public:
    QueueDispatcher() : ui_thread_(std::this_thread::get_id()) {}

    void post(std::function<void()> task) override;
    bool is_ui_thread() const override { return std::this_thread::get_id() == ui_thread_; }

    /// Runs the queued tasks (and the ones they post) until the queue is empty; returns how many ran.
    std::size_t run_pending();
    /// Runs tasks until `condition()` holds; false when `timeout` passes first. The condition is
    /// checked after every task and every few milliseconds (it may depend on flags other threads set).
    bool run_until(const std::function<bool()>& condition, std::chrono::milliseconds timeout);

private:
    const std::thread::id ui_thread_;
    std::mutex mutex_;
    std::condition_variable wake_;
    std::deque<std::function<void()>> queue_;
};

}  // namespace fileem
