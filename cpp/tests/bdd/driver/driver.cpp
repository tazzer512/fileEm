#include "driver.h"

#include <QCoreApplication>
#include <QThread>

#include <stdexcept>

#include "ui/main_window.h"

namespace fileem::bdd {

Driver::Driver() = default;
Driver::~Driver() = default;

void Driver::start_main_window() {
    if (QCoreApplication::instance() == nullptr) {
        throw std::runtime_error("the driver needs a QApplication");
    }
    window_ = std::make_unique<fileem::ui::MainWindow>();
    window_->show();
}

fileem::ui::MainWindow& Driver::main_window() {
    if (!window_) {
        throw std::runtime_error("the main window is not started");
    }
    return *window_;
}

bool Driver::main_window_visible() const {
    return window_ && window_->isVisible();
}

bool Driver::wait_until(const std::function<bool()>& condition, std::chrono::milliseconds timeout) {
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (true) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        if (condition()) {
            return true;
        }
        if (std::chrono::steady_clock::now() >= deadline) {
            return false;
        }
        QThread::msleep(1);  // yield between polls; the waiting itself is bounded by the condition
    }
}

}  // namespace fileem::bdd
