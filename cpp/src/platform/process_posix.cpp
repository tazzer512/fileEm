// Starting programs on Linux and macOS: fork + exec with an argument vector. The program never goes through
// a shell. Only async-signal-safe calls run between fork and exec.
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cerrno>
#include <cstring>

#include "core/fs_util.h"
#include "core/posix_pipe.h"
#include "platform/process.h"

namespace fileem::platform {

namespace {

constexpr std::size_t kMaxOutput = 1 << 20;

std::vector<char*> c_args(const std::vector<std::string>& argv) {
    std::vector<char*> out;
    out.reserve(argv.size() + 1);
    for (const auto& a : argv) {
        out.push_back(const_cast<char*>(a.c_str()));
    }
    out.push_back(nullptr);
    return out;
}

// In the child: stdin from /dev/null, stdout and stderr to `out_fd` (or /dev/null), then exec.
// Reports a failure through `error_fd` (close-on-exec: it is silent when exec works).
[[noreturn]] void child_exec(char* const* args, const char* cwd, int out_fd, int error_fd) {
    const int devnull = ::open("/dev/null", O_RDWR);
    if (devnull >= 0) {
        ::dup2(devnull, 0);
    }
    const int target = out_fd >= 0 ? out_fd : devnull;
    if (target >= 0) {
        ::dup2(target, 1);
        ::dup2(target, 2);
    }
    if (cwd != nullptr && ::chdir(cwd) != 0) {
        const int e = errno;
        const ssize_t ignored = ::write(error_fd, &e, sizeof e);
        (void)ignored;
        ::_exit(127);
    }
    ::execvp(args[0], args);
    const int e = errno;
    const ssize_t ignored = ::write(error_fd, &e, sizeof e);
    (void)ignored;
    ::_exit(127);
}

std::string exec_error(const std::string& program, int err) {
    return "Cannot start " + program + ": " + std::strerror(err);
}

class PosixLauncher final : public Launcher {
public:
    std::string start(const std::vector<std::string>& argv, const std::filesystem::path& cwd) override {
        if (argv.empty()) {
            return "No program to start.";
        }
        auto args = c_args(argv);
        const std::string dir = cwd.empty() ? std::string() : cwd.string();
        int err_pipe[2];
        if (posix::cloexec_pipe(err_pipe) != 0) {
            return exec_error(argv[0], errno);
        }
        const pid_t pid = ::fork();
        if (pid < 0) {
            const int e = errno;
            ::close(err_pipe[0]);
            ::close(err_pipe[1]);
            return exec_error(argv[0], e);
        }
        if (pid == 0) {
            // Double fork: the program is not our child, so it never becomes a zombie.
            ::setsid();
            if (::fork() != 0) {
                ::_exit(0);
            }
            child_exec(args.data(), dir.empty() ? nullptr : dir.c_str(), -1, err_pipe[1]);
        }
        ::close(err_pipe[1]);
        int status = 0;
        while (::waitpid(pid, &status, 0) < 0 && errno == EINTR) {
        }
        int err = 0;
        ssize_t n;
        do {
            n = ::read(err_pipe[0], &err, sizeof err);
        } while (n < 0 && errno == EINTR);
        ::close(err_pipe[0]);
        return n == static_cast<ssize_t>(sizeof err) ? exec_error(argv[0], err) : std::string();
    }

    ProcessResult run(const std::vector<std::string>& argv, std::chrono::milliseconds timeout) override {
        ProcessResult result;
        if (argv.empty()) {
            result.error = "No program to run.";
            return result;
        }
        auto args = c_args(argv);
        int out_pipe[2];
        int err_pipe[2];
        if (posix::cloexec_pipe(out_pipe) != 0) {
            result.error = exec_error(argv[0], errno);
            return result;
        }
        if (posix::cloexec_pipe(err_pipe) != 0) {
            result.error = exec_error(argv[0], errno);
            ::close(out_pipe[0]);
            ::close(out_pipe[1]);
            return result;
        }
        const pid_t pid = ::fork();
        if (pid < 0) {
            result.error = exec_error(argv[0], errno);
            for (const int fd : {out_pipe[0], out_pipe[1], err_pipe[0], err_pipe[1]}) {
                ::close(fd);
            }
            return result;
        }
        if (pid == 0) {
            child_exec(args.data(), nullptr, out_pipe[1], err_pipe[1]);
        }
        ::close(out_pipe[1]);
        ::close(err_pipe[1]);
        int exec_errno = 0;
        ssize_t n;
        do {
            n = ::read(err_pipe[0], &exec_errno, sizeof exec_errno);
        } while (n < 0 && errno == EINTR);
        ::close(err_pipe[0]);
        if (n == static_cast<ssize_t>(sizeof exec_errno)) {
            int status = 0;
            while (::waitpid(pid, &status, 0) < 0 && errno == EINTR) {
            }
            ::close(out_pipe[0]);
            result.error = exec_error(argv[0], exec_errno);
            return result;
        }
        result.started = true;
        const auto deadline = std::chrono::steady_clock::now() + timeout;
        char buffer[4096];
        for (;;) {
            const auto left =
                std::chrono::duration_cast<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now());
            if (left.count() <= 0) {
                result.timed_out = true;
                break;
            }
            pollfd pfd{out_pipe[0], POLLIN, 0};
            const int ready = ::poll(&pfd, 1, static_cast<int>(left.count()));
            if (ready < 0 && errno == EINTR) {
                continue;
            }
            if (ready == 0) {
                result.timed_out = true;
                break;
            }
            if (ready < 0) {
                break;
            }
            const ssize_t got = ::read(out_pipe[0], buffer, sizeof buffer);
            if (got > 0) {
                if (result.output.size() < kMaxOutput) {
                    result.output.append(buffer, static_cast<std::size_t>(got));
                }
            } else if (got == 0 || errno != EINTR) {
                break;  // the program closed its output: it is (about to be) done
            }
        }
        ::close(out_pipe[0]);
        if (result.timed_out) {
            ::kill(pid, SIGKILL);
        }
        int status = 0;
        while (::waitpid(pid, &status, 0) < 0 && errno == EINTR) {
        }
        if (WIFEXITED(status)) {
            result.exit_code = WEXITSTATUS(status);
        }
        return result;
    }

    std::string open_file(const std::filesystem::path& p) override {
#if defined(__APPLE__)
        return start({"open", fs_util::to_utf8(p)}, {});  // LaunchServices: the default application
#else
        return start({"xdg-open", fs_util::to_utf8(p)}, {});
#endif
    }
};

}  // namespace

Launcher& system_launcher() {
    static PosixLauncher launcher;
    return launcher;
}

}  // namespace fileem::platform
