#include "ui/termination.h"

#include "ui/main_window.h"

#ifndef _WIN32
#include <fcntl.h>
#include <unistd.h>

#include <QPointer>
#include <QSocketNotifier>
#include <csignal>

namespace fileem::ui {

namespace {
int g_write_fd = -1;

extern "C" void on_signal(int) {
    const char byte = 1;
    const int saved = errno;
    if (g_write_fd >= 0) {
        const ssize_t ignored = ::write(g_write_fd, &byte, 1);
        static_cast<void>(ignored);  // nothing to do when the pipe is full: a wake-up is pending anyway
    }
    errno = saved;
}
}  // namespace

struct TerminationHandler::Impl {
    int fds[2] = {-1, -1};
    QSocketNotifier* notifier = nullptr;
    struct sigaction old_term {};
    struct sigaction old_hup {};
    struct sigaction old_int {};
};

TerminationHandler::TerminationHandler(MainWindow& window) : QObject(nullptr), impl_(new Impl) {
    if (::pipe(impl_->fds) != 0) {
        return;
    }
    for (int fd : impl_->fds) {
        ::fcntl(fd, F_SETFD, FD_CLOEXEC);
        ::fcntl(fd, F_SETFL, ::fcntl(fd, F_GETFL) | O_NONBLOCK);
    }
    g_write_fd = impl_->fds[1];
    struct sigaction sa {};
    sa.sa_handler = on_signal;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = SA_RESTART;
    ::sigaction(SIGTERM, &sa, &impl_->old_term);
    ::sigaction(SIGHUP, &sa, &impl_->old_hup);
    ::sigaction(SIGINT, &sa, &impl_->old_int);
    impl_->notifier = new QSocketNotifier(impl_->fds[0], QSocketNotifier::Read, this);
    QPointer<MainWindow> target(&window);  // the window may be gone first (a test's order of destruction)
    connect(impl_->notifier, &QSocketNotifier::activated, this, [this, target] {
        char buffer[16];
        while (::read(impl_->fds[0], buffer, sizeof buffer) > 0) {
        }
        if (target) {
            target->terminate();
        }
    });
}

TerminationHandler::~TerminationHandler() {
    if (impl_->fds[0] >= 0) {
        ::sigaction(SIGTERM, &impl_->old_term, nullptr);
        ::sigaction(SIGHUP, &impl_->old_hup, nullptr);
        ::sigaction(SIGINT, &impl_->old_int, nullptr);
        g_write_fd = -1;
        ::close(impl_->fds[0]);
        ::close(impl_->fds[1]);
    }
    delete impl_;
}

}  // namespace fileem::ui

#else

namespace fileem::ui {

struct TerminationHandler::Impl {};

TerminationHandler::TerminationHandler(MainWindow&) : QObject(nullptr), impl_(new Impl) {}
TerminationHandler::~TerminationHandler() {
    delete impl_;
}

}  // namespace fileem::ui

#endif
