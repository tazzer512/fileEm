#pragma once
// Autosave's Ticker on a QTimer.

#include <QTimer>

#include "core/autosave.h"

namespace fileem::ui {

class QtTicker final : public Ticker {
public:
    explicit QtTicker(QObject* parent = nullptr) : timer_(parent) {}
    void start(std::chrono::milliseconds interval, std::function<void()> on_tick) override {
        timer_.stop();
        timer_.disconnect();
        QObject::connect(&timer_, &QTimer::timeout, [tick = std::move(on_tick)] { tick(); });
        timer_.start(static_cast<int>(interval.count()));
    }
    void stop() override { timer_.stop(); }

private:
    QTimer timer_;
};

}  // namespace fileem::ui
