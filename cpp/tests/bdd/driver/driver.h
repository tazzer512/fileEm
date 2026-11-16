#pragma once
// The C++ counterpart of the Java tests' package-private hooks: step definitions talk to the app
// only through this class (it may know widgets). It will also own the fakes (launch recorder,
// test trash, fake ejector/drives, fake clock, in-memory clipboard, listing gates) as milestones
// need them. M0: start the main window, pump events, wait for conditions.

#include <chrono>
#include <functional>
#include <memory>

namespace fileem::ui {
class MainWindow;
}

namespace fileem::bdd {

class Driver {
public:
    Driver();
    ~Driver();
    Driver(const Driver&) = delete;
    Driver& operator=(const Driver&) = delete;

    /// Shows the main window. A QApplication must exist (the runner creates it).
    void start_main_window();
    fileem::ui::MainWindow& main_window();
    bool main_window_visible() const;

    /// Pumps the event loop until `condition` holds or `timeout` passes; returns the condition.
    /// Never sleeps for a fixed time.
    bool wait_until(const std::function<bool()>& condition,
                    std::chrono::milliseconds timeout = std::chrono::seconds(10));

private:
    std::unique_ptr<fileem::ui::MainWindow> window_;
};

}  // namespace fileem::bdd
