#pragma once
// The process being asked to end (port of the Java shutdown hooks): on POSIX SIGTERM, SIGHUP and
// SIGINT are turned into a call of MainWindow::terminate() on the UI thread (a self-pipe read by a
// QSocketNotifier: the signal handler itself only writes a byte). On Windows the end of the session is
// Qt's commitDataRequest, which MainWindow handles itself; this class does nothing there.

#include <QObject>

namespace fileem::ui {

class MainWindow;

class TerminationHandler : public QObject {
    Q_OBJECT

public:
    /// At most one at a time; the previous signal handlers come back with the destructor.
    explicit TerminationHandler(MainWindow& window);
    ~TerminationHandler() override;
    TerminationHandler(const TerminationHandler&) = delete;
    TerminationHandler& operator=(const TerminationHandler&) = delete;

private:
    struct Impl;
    Impl* impl_ = nullptr;
};

}  // namespace fileem::ui
