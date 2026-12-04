#include "ops/durable.h"

#include "ops/io_error.h"

#include <fcntl.h>
#include <unistd.h>

namespace fileem::ops::durable {

bool batching_available() {
#if defined(__linux__)
    return true;
#else
    return false;
#endif
}

void flush_file(const std::filesystem::path& p) {
    const int fd = ::open(p.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        throw_last_error();
    }
#if defined(__APPLE__)
    // fsync only reaches the drive's cache on macOS; F_FULLFSYNC flushes the drive (fsync where it can't)
    int rc = ::fcntl(fd, F_FULLFSYNC);
    if (rc != 0) {
        rc = ::fsync(fd);
    }
#else
    const int rc = ::fsync(fd);
#endif
    const auto e = last_error();
    ::close(fd);
    if (rc != 0) {
        throw IoError(e);
    }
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
