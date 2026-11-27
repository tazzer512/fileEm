#include "ui/keep_above.h"

#include <QEvent>

namespace fileem::ui {

KeepAbove::KeepAbove(QWidget* owner, QWidget* window) : QObject(window), window_(window) {
    setObjectName(QStringLiteral("keep-above"));
    if (owner != nullptr) {
        owner->installEventFilter(this);
    }
}

KeepAbove* KeepAbove::of(const QWidget* window) {
    return window != nullptr ? window->findChild<KeepAbove*>(QStringLiteral("keep-above"), Qt::FindDirectChildrenOnly)
                             : nullptr;
}

bool KeepAbove::eventFilter(QObject* watched, QEvent* event) {
    if (event->type() == QEvent::WindowActivate && window_ && window_->isVisible() && !window_->isMinimized()) {
        ++raised_;
        window_->raise();  // no activation: the owner keeps the keys
    }
    return QObject::eventFilter(watched, event);
}

}  // namespace fileem::ui
