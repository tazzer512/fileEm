#pragma once
// Keeps a window above its owner on Wayland. An application can't raise a window there (QWidget::raise does nothing);
// only the compositor stacks windows, and it keeps a window above the one named as its parent (xdg_toplevel.set_parent).
// Qt sends that for a transient parent only, which would also let a window-modal dialog on the owner block the window
// (see ui/keep_above), so this sends it itself and Qt never hears of it. Does nothing on other platforms.

#include <QObject>
#include <QPointer>
#include <QWidget>

namespace fileem::ui {

class WaylandParent : public QObject {
    Q_OBJECT

public:
    /// Makes `owner` the compositor's parent of `window`, each time either gets a new surface; dies with `window`.
    WaylandParent(QWidget* owner, QWidget* window);
    /// How often the compositor was told (tests: Wayland has no way to ask for the stacking order).
    int linked() const { return linked_; }
    /// The link of `window`, if it has one.
    static WaylandParent* of(const QWidget* window);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private Q_SLOTS:
    void link();

private:
    void follow(QWidget* w);

    QPointer<QWidget> owner_;
    QPointer<QWidget> window_;
    int linked_ = 0;
};

}  // namespace fileem::ui
