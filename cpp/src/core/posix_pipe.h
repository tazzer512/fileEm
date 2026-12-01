#pragma once
// A pipe whose ends are closed on exec (POSIX only). Linux has pipe2(O_CLOEXEC), which sets the flag
// atomically; macOS lacks pipe2, so the flag is set right after (no other thread forks between: the
// launchers that use it fork on the same thread, and exec'd children of other threads may at worst
// inherit an end for the life of that child).
#ifndef _WIN32
#include <fcntl.h>
#include <unistd.h>

namespace fileem::posix {

/// pipe2(fds, O_CLOEXEC) where it exists; 0 on success, -1 with errno set otherwise.
inline int cloexec_pipe(int fds[2]) {
#if defined(__linux__)
    return ::pipe2(fds, O_CLOEXEC);
#else
    if (::pipe(fds) != 0) {
        return -1;
    }
    for (int i = 0; i < 2; ++i) {
        if (::fcntl(fds[i], F_SETFD, FD_CLOEXEC) != 0) {
            ::close(fds[0]);
            ::close(fds[1]);
            return -1;
        }
    }
    return 0;
#endif
}

}  // namespace fileem::posix
#endif
