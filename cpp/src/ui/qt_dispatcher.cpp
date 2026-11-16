#include "ui/qt_dispatcher.h"

#include <QMetaObject>
#include <QThread>

namespace fileem::ui {

void QtDispatcher::post(std::function<void()> task) {
    QMetaObject::invokeMethod(this, [task = std::move(task)] { task(); }, Qt::QueuedConnection);
}

bool QtDispatcher::is_ui_thread() const {
    return QThread::currentThread() == thread();
}

}  // namespace fileem::ui
