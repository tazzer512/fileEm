#pragma once
// Keeps the session file up to date while the app runs, so settings survive a crash, a kill or a
// logout (port of Autosave). Every 2 s it collects the current state (on the UI thread) and writes
// it in the background when something changed. The timer is a Ticker: Qt's QTimer in the app,
// ManualTicker in tests.

#include <chrono>
#include <functional>
#include <future>

#include "core/dispatcher.h"
#include "core/session.h"

namespace fileem {

class Ticker {
public:
    virtual ~Ticker() = default;
    /// Calls `on_tick` every `interval` on the UI thread until stop().
    virtual void start(std::chrono::milliseconds interval, std::function<void()> on_tick) = 0;
    virtual void stop() = 0;
};

/// A ticker driven by hand: fire() is one interval passing.
class ManualTicker final : public Ticker {
public:
    void start(std::chrono::milliseconds interval, std::function<void()> on_tick) override {
        interval_ = interval;
        on_tick_ = std::move(on_tick);
        running_ = true;
    }
    void stop() override { running_ = false; }

    bool running() const { return running_; }
    std::chrono::milliseconds interval() const { return interval_; }
    void fire() {
        if (running_ && on_tick_) {
            on_tick_();
        }
    }

private:
    std::chrono::milliseconds interval_{0};
    std::function<void()> on_tick_;
    bool running_ = false;
};

class Autosave {
public:
    static constexpr std::chrono::milliseconds kInterval{2000};

    /// `collect` copies the app state into the session; it runs on the UI thread. The session and
    /// the ticker must outlive the Autosave.
    Autosave(Session& session, std::function<void()> collect, Ticker& ticker)
        : session_(session), collect_(std::move(collect)), ticker_(ticker) {}
    ~Autosave() { stop(); }
    Autosave(const Autosave&) = delete;
    Autosave& operator=(const Autosave&) = delete;

    void start();
    void stop();

    /// Collects the state and writes it in the background if it changed; the future is valid()
    /// only when a write was queued. This is what each tick does.
    std::future<void> save_in_background();
    /// Waits for the write the last tick queued (tests; the app never needs to).
    void wait_for_tick_write();
    /// Collects the state and writes it now (on close).
    void save_now();
    /// The last save at shutdown (SIGTERM, logout), called from a thread that is not the UI thread:
    /// collects on the UI thread if it answers within `wait`, then writes whatever the session
    /// holds. From the UI thread itself it collects directly.
    void save_on_shutdown(Dispatcher& ui, std::chrono::milliseconds wait = std::chrono::milliseconds(1000));

private:
    Session& session_;
    std::function<void()> collect_;
    Ticker& ticker_;
    std::future<void> tick_write_;
};

}  // namespace fileem
