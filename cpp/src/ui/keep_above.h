#pragma once
// Java's owned stages stay above their owner. Qt's way to say that (a transient parent) also makes a window-modal
// dialog on the owner block the window, and the progress, Properties and preview windows must stay usable under such
// dialogs; so these windows are parentless and are raised whenever the owner is activated (Windows and most X11 window
// managers raise a window when it is activated, which would bury them).

#include <QObject>
#include <QPointer>
#include <QWidget>

namespace fileem::ui {

class KeepAbove : public QObject {
    Q_OBJECT

public:
    /// Raises `window` (when it shows) each time `owner` is activated; the filter dies with `window`.
    KeepAbove(QWidget* owner, QWidget* window);
    /// How often it raised (tests: the offscreen platform has no stacking order to look at).
    int raised() const { return raised_; }
    /// The filter of `window`, if it has one.
    static KeepAbove* of(const QWidget* window);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    QPointer<QWidget> window_;
    int raised_ = 0;
};

}  // namespace fileem::ui
