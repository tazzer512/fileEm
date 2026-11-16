#include "ops/durable.h"

#include "ops/io_error.h"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif

namespace fileem::ops::durable {

bool batching_available() {
#if defined(__linux__)
    return true;
#else
    return false;
#endif
}

void flush_file(const std::filesystem::path& p) {
#ifdef _WIN32
    const HANDLE h = CreateFileW(p.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                 nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        const auto e = last_error();
        if (e == std::errc::permission_denied) {
            return;  // a read-only copy cannot be opened for flushing on Windows
        }
        throw IoError(e);
    }
    const BOOL ok = FlushFileBuffers(h);
    const auto e = last_error();
    CloseHandle(h);
    if (!ok) {
        throw IoError(e);
    }
#else
    const int fd = ::open(p.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        throw_last_error();
    }
    const int rc = ::fsync(fd);
    const auto e = last_error();
    ::close(fd);
    if (rc != 0) {
        throw IoError(e);
    }
#endif
}

bool sync_file_system(const std::filesystem::path& dir) {
#if defined(__linux__)
    const int fd = ::open(dir.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (fd < 0) {
        return false;
    }
    const bool ok = ::syncfs(fd) == 0;
    ::close(fd);
    return ok;
#else
    (void)dir;
    return false;
#endif
}

}  // namespace fileem::ops::durable
