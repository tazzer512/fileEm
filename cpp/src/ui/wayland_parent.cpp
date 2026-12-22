#include "ui/wayland_parent.h"

#include <QEvent>

#ifdef FILEEM_WAYLAND_DECORATION  // Qt's WaylandClient with its private headers (src/ui/CMakeLists.txt)
#include <QWindow>
#include <QtWaylandClient/private/wayland-xdg-shell-client-protocol.h>
#include <qpa/qplatformwindow_p.h>
#endif

namespace fileem::ui {

#ifdef FILEEM_WAYLAND_DECORATION
namespace {

using NativeWindow = QNativeInterface::Private::QWaylandWindow;

/// Null on another platform, or before the widget has a native window.
NativeWindow* native(const QWidget* w) {
    QWindow* handle = w != nullptr ? w->windowHandle() : nullptr;
    return handle != nullptr && handle->handle() != nullptr ? handle->nativeInterface<NativeWindow>() : nullptr;
}

}  // namespace
#endif

WaylandParent::WaylandParent(QWidget* owner, QWidget* window) : QObject(window), owner_(owner), window_(window) {
    setObjectName(QStringLiteral("wayland-parent"));
    for (QWidget* w : {owner, window}) {
        if (w != nullptr) {
            w->installEventFilter(this);
            follow(w);
        }
    }
    link();
}

WaylandParent* WaylandParent::of(const QWidget* window) {
    return window != nullptr
               ? window->findChild<WaylandParent*>(QStringLiteral("wayland-parent"), Qt::FindDirectChildrenOnly)
               : nullptr;
}

bool WaylandParent::eventFilter(QObject* watched, QEvent* event) {
    // by the show event the native window is there, but not its toplevel: that comes with surfaceRoleCreated
    if (event->type() == QEvent::Show && watched->isWidgetType()) {
        follow(static_cast<QWidget*>(watched));
        link();
    }
    return QObject::eventFilter(watched, event);
}

void WaylandParent::follow(QWidget* w) {
#ifdef FILEEM_WAYLAND_DECORATION
    if (NativeWindow* n = native(w)) {
        // hiding a window destroys its toplevel and showing it makes a new one, without a parent
        connect(n, &NativeWindow::surfaceRoleCreated, this, &WaylandParent::link, Qt::UniqueConnection);
    }
#else
    Q_UNUSED(w)
#endif
}

void WaylandParent::link() {
#ifdef FILEEM_WAYLAND_DECORATION
    NativeWindow* parent = native(owner_);
    NativeWindow* child = native(window_);
    if (parent == nullptr || child == nullptr) {
        return;
    }
    auto* parent_role = parent->surfaceRole<::xdg_toplevel>();
    auto* child_role = child->surfaceRole<::xdg_toplevel>();
    if (parent_role != nullptr && child_role != nullptr) {
        xdg_toplevel_set_parent(child_role, parent_role);
        ++linked_;
    }
#endif
}

}  // namespace fileem::ui
