// Linux backend: one inotify instance, read on a job of its own. Opens, reads and closes are not
// in the mask (a listing or a thumbnail read opens files, and would refresh the folder forever).
#include <poll.h>
#include <sys/eventfd.h>
#include <sys/inotify.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cerrno>
#include <cstddef>
#include <mutex>

#include "platform/dir_watcher_backend.h"

namespace fileem::platform {

namespace {

class InotifyBackend final : public WatchBackend {
public:
    InotifyBackend(Jobs& jobs, WatchSink& sink, JobHandle& job) : sink_(sink) {
        fd_ = ::inotify_init1(IN_CLOEXEC | IN_NONBLOCK);
        wake_ = ::eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
        if (fd_ < 0 || wake_ < 0) {
            return;
        }
        job = jobs.io([this](std::stop_token token) { loop(token); }, [] {});
    }

    ~InotifyBackend() override {
        if (fd_ >= 0) {
            ::close(fd_);
        }
        if (wake_ >= 0) {
            ::close(wake_);
        }
    }

    bool ok() const { return fd_ >= 0 && wake_ >= 0; }

    std::optional<int> add(const std::filesystem::path& dir) override {
        const int wd = ::inotify_add_watch(fd_, dir.c_str(),
                                           IN_CREATE | IN_DELETE | IN_MODIFY | IN_ATTRIB | IN_MOVED_FROM | IN_MOVED_TO |
                                               IN_DELETE_SELF | IN_MOVE_SELF | IN_ONLYDIR | IN_EXCL_UNLINK);
        if (wd < 0) {
            return std::nullopt;
        }
        return wd;
    }

    void remove(int id) override { ::inotify_rm_watch(fd_, id); }

    std::string identity(const std::filesystem::path& dir) override {
        struct stat st {};
        if (::stat(dir.c_str(), &st) != 0) {
            return {};
        }
        return std::to_string(static_cast<unsigned long long>(st.st_dev)) + ":" +
               std::to_string(static_cast<unsigned long long>(st.st_ino));
    }

    void stop() override {
        if (wake_ >= 0) {
            const std::uint64_t one = 1;
            const ssize_t ignored = ::write(wake_, &one, sizeof one);
            (void)ignored;
        }
    }

private:
    void loop(std::stop_token token) {
        const std::stop_callback wake(token, [this] { stop(); });
        alignas(inotify_event) char buffer[16384];
        while (!token.stop_requested()) {
            pollfd fds[2] = {{fd_, POLLIN, 0}, {wake_, POLLIN, 0}};
            const int ready = ::poll(fds, 2, -1);
            if (ready < 0) {
                if (errno == EINTR) {
                    continue;
                }
                return;
            }
            if ((fds[1].revents & POLLIN) != 0) {
                return;
            }
            if ((fds[0].revents & POLLIN) == 0) {
                continue;
            }
            const ssize_t n = ::read(fd_, buffer, sizeof buffer);
            if (n <= 0) {
                continue;
            }
            for (ssize_t offset = 0; offset < n;) {
                const auto* ev = reinterpret_cast<const inotify_event*>(buffer + offset);
                offset += static_cast<ssize_t>(sizeof(inotify_event) + ev->len);
                if ((ev->mask & IN_Q_OVERFLOW) != 0) {
                    sink_.dropped();  // events were lost: anything may have changed
                } else if ((ev->mask & IN_IGNORED) != 0) {
                    sink_.gone(ev->wd);
                } else {
                    sink_.changed(ev->wd);
                }
            }
        }
    }

    WatchSink& sink_;
    int fd_ = -1;
    int wake_ = -1;
};

}  // namespace

std::unique_ptr<WatchBackend> make_watch_backend(Jobs& jobs, WatchSink& sink, JobHandle& job) {
    auto backend = std::make_unique<InotifyBackend>(jobs, sink, job);
    if (!backend->ok()) {
        return nullptr;
    }
    return backend;
}

}  // namespace fileem::platform
