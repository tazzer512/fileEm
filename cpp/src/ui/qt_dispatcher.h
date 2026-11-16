#pragma once
// The Dispatcher the app runs on: posts to the GUI thread's event loop (queued invocation).

#include <QObject>

#include "core/dispatcher.h"

namespace fileem::ui {

class QtDispatcher final : public QObject, public Dispatcher {
public:
    explicit QtDispatcher(QObject* parent = nullptr) : QObject(parent) {}
    void post(std::function<void()> task) override;
    bool is_ui_thread() const override;
};

}  // namespace fileem::ui
