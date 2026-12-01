#include "ops/fs_ops.h"

#include <algorithm>
#include <chrono>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/types.h>
#include <unistd.h>

#include <cerrno>
#include <cstdio>
#include <cstring>
#endif
#if defined(__APPLE__)
#include <stdio.h>  // renamex_np
#endif

namespace fileem::ops::sys {

namespace {

[[noreturn]] void throw_ec(const std::error_code& ec) {
    throw IoError(ec);
}

#ifdef _WIN32

Stamp stamp_from_file_time(const FILETIME& ft) {
    ULARGE_INTEGER u;
    u.LowPart = ft.dwLowDateTime;
    u.HighPart = ft.dwHighDateTime;
    constexpr std::uint64_t kEpochDiff = 116444736000000000ULL;  // 1601 -> 1970 in 100 ns
    const std::uint64_t t = u.QuadPart >= kEpochDiff ? u.QuadPart - kEpochDiff : 0;
    return Stamp{static_cast<std::int64_t>(t / 10000000ULL), static_cast<std::int64_t>((t % 10000000ULL) * 100)};
}

FILETIME file_time_from_stamp(const Stamp& s) {
    constexpr std::uint64_t kEpochDiff = 116444736000000000ULL;
    ULARGE_INTEGER u;
    u.QuadPart =
        static_cast<std::uint64_t>(s.sec) * 10000000ULL + static_cast<std::uint64_t>(s.nsec) / 100 + kEpochDiff;
    FILETIME ft;
    ft.dwLowDateTime = u.LowPart;
    ft.dwHighDateTime = u.HighPart;
    return ft;
}

class Handle {
public:
    explicit Handle(HANDLE h = INVALID_HANDLE_VALUE) : h_(h) {}
    ~Handle() { reset(); }
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    bool valid() const { return h_ != INVALID_HANDLE_VALUE; }
    HANDLE get() const { return h_; }
    void reset() {
        if (h_ != INVALID_HANDLE_VALUE) {
            CloseHandle(h_);
            h_ = INVALID_HANDLE_VALUE;
        }
    }

private:
    HANDLE h_;
};

constexpr DWORD kShareAll = FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE;

#else

class Fd {
public:
    explicit Fd(int fd = -1) : fd_(fd) {}
    ~Fd() {
        if (fd_ >= 0) {
            ::close(fd_);
        }
    }
    Fd(const Fd&) = delete;
    Fd& operator=(const Fd&) = delete;
    int get() const { return fd_; }
    bool valid() const { return fd_ >= 0; }
    /// Closes now and reports a failure (a delayed write error shows up here).
    void close_checked() {
        const int fd = fd_;
        fd_ = -1;
        if (fd >= 0 && ::close(fd) != 0) {
            throw_last_error();
        }
    }

private:
    int fd_;
};

Stamp stamp_of(const timespec& t) {
    return Stamp{static_cast<std::int64_t>(t.tv_sec), static_cast<std::int64_t>(t.tv_nsec)};
}

timespec timespec_of(const Stamp& s) {
    timespec t{};
    t.tv_sec = static_cast<time_t>(s.sec);
    t.tv_nsec = static_cast<long>(s.nsec);
    return t;
}

fs::file_type type_of(mode_t m) {
    if (S_ISREG(m)) {
        return fs::file_type::regular;
    }
    if (S_ISDIR(m)) {
        return fs::file_type::directory;
    }
    if (S_ISLNK(m)) {
        return fs::file_type::symlink;
    }
    if (S_ISBLK(m)) {
        return fs::file_type::block;
    }
    if (S_ISCHR(m)) {
        return fs::file_type::character;
    }
    if (S_ISFIFO(m)) {
        return fs::file_type::fifo;
    }
    if (S_ISSOCK(m)) {
        return fs::file_type::socket;
    }
    return fs::file_type::unknown;
}

#endif

}  // namespace

// ---- attributes ----

std::optional<Attr> try_stat_nofollow(const fs::path& p) {
#ifdef _WIN32
    WIN32_FILE_ATTRIBUTE_DATA d;
    if (!GetFileAttributesExW(p.c_str(), GetFileExInfoStandard, &d)) {
        return std::nullopt;
    }
    Attr a;
    std::error_code ec;
    a.type = fs::symlink_status(p, ec).type();
    if (ec) {
        a.type = fs::file_type::unknown;
    }
    a.size = (static_cast<std::uint64_t>(d.nFileSizeHigh) << 32) | d.nFileSizeLow;
    a.mtime = stamp_from_file_time(d.ftLastWriteTime);
    a.atime = stamp_from_file_time(d.ftLastAccessTime);
    return a;
#else
    struct stat st;
    if (::lstat(p.c_str(), &st) != 0) {
        return std::nullopt;
    }
    Attr a;
    a.type = type_of(st.st_mode);
    a.size = static_cast<std::uint64_t>(st.st_size);
#if defined(__APPLE__)
    a.mtime = stamp_of(st.st_mtimespec);
    a.atime = stamp_of(st.st_atimespec);
#else
    a.mtime = stamp_of(st.st_mtim);
    a.atime = stamp_of(st.st_atim);
#endif
    a.mode = st.st_mode & 0777;
    return a;
#endif
}

Attr stat_nofollow(const fs::path& p) {
    if (auto a = try_stat_nofollow(p)) {
        return *a;
    }
    throw_last_error();
}

bool exists_nofollow(const fs::path& p) {
    return try_stat_nofollow(p).has_value();
}

bool is_directory_nofollow(const fs::path& p) {
    const auto a = try_stat_nofollow(p);
    return a && a->is_directory();
}

std::vector<fs::path> list_directory(const fs::path& dir) {
    std::error_code ec;
    fs::directory_iterator it(dir, ec);
    if (ec) {
        throw_ec(ec);
    }
    std::vector<fs::path> out;
    for (const fs::directory_iterator end; it != end;) {
        out.push_back(it->path());
        it.increment(ec);
        if (ec) {
            throw_ec(ec);
        }
    }
    return out;
}

// ---- create / remove / rename ----

void create_directory(const fs::path& p) {
#ifdef _WIN32
    if (!CreateDirectoryW(p.c_str(), nullptr)) {
        throw_last_error();
    }
#else
    if (::mkdir(p.c_str(), 0777) != 0) {
        throw_last_error();
    }
#endif
}

void create_file_exclusive(const fs::path& p) {
#ifdef _WIN32
    Handle h(CreateFileW(p.c_str(), GENERIC_WRITE, kShareAll, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr));
    if (!h.valid()) {
        throw_last_error();
    }
#else
    Fd fd(::open(p.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0666));
    if (!fd.valid()) {
        throw_last_error();
    }
    fd.close_checked();
#endif
}

void remove_one(const fs::path& p) {
#ifdef _WIN32
    std::error_code ec;
    fs::remove(p, ec);  // a link or junction is removed itself
    if (ec == std::errc::permission_denied) {
        const DWORD attributes = GetFileAttributesW(p.c_str());
        if (attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_READONLY) != 0) {
            SetFileAttributesW(p.c_str(), attributes & ~static_cast<DWORD>(FILE_ATTRIBUTE_READONLY));
            ec.clear();
            fs::remove(p, ec);
        }
    }
    if (ec) {
        throw_ec(ec);
    }
#else
    if (std::remove(p.c_str()) != 0) {  // unlink, or rmdir for a folder; never follows a link
        throw_last_error();
    }
#endif
}

void rename_noreplace(const fs::path& from, const fs::path& to) {
#ifdef _WIN32
    if (!MoveFileExW(from.c_str(), to.c_str(), 0)) {
        throw_last_error();
    }
#else
#if defined(__linux__)
    if (::renameat2(AT_FDCWD, from.c_str(), AT_FDCWD, to.c_str(), RENAME_NOREPLACE) == 0) {
        return;
    }
    const std::error_code e = last_error();
    // file systems without RENAME_NOREPLACE (some FUSE and network ones) fall back to check + rename
    if (e != std::errc::invalid_argument && e != std::errc::function_not_supported &&
        e != std::errc::operation_not_supported) {
        throw_ec(e);
    }
#endif
#if defined(__APPLE__)
    if (::renamex_np(from.c_str(), to.c_str(), RENAME_EXCL) == 0) {
        return;
    }
    const std::error_code e = last_error();
    // file systems without RENAME_EXCL (some network and FAT ones) fall back to check + rename
    if (e != std::errc::invalid_argument && e != std::errc::function_not_supported &&
        e != std::errc::operation_not_supported) {
        throw_ec(e);
    }
#endif
    if (exists_nofollow(to)) {
        throw_errc(std::errc::file_exists);
    }
    if (::rename(from.c_str(), to.c_str()) != 0) {
        throw_last_error();
    }
#endif
}

void rename_replace(const fs::path& from, const fs::path& to) {
#ifdef _WIN32
    if (!MoveFileExW(from.c_str(), to.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        throw_last_error();
    }
#else
    if (::rename(from.c_str(), to.c_str()) != 0) {
        throw_last_error();
    }
#endif
}

// ---- copying ----

bool set_times(const fs::path& p, const Stamp& mtime, const Stamp& atime) {
#ifdef _WIN32
    Handle h(CreateFileW(p.c_str(), FILE_WRITE_ATTRIBUTES, kShareAll, nullptr, OPEN_EXISTING,
                         FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
    if (!h.valid()) {
        return false;
    }
    const FILETIME m = file_time_from_stamp(mtime);
    const FILETIME a = file_time_from_stamp(atime);
    return SetFileTime(h.get(), nullptr, &a, &m) != 0;
#else
    const timespec times[2] = {timespec_of(atime), timespec_of(mtime)};
    return ::utimensat(AT_FDCWD, p.c_str(), times, AT_SYMLINK_NOFOLLOW) == 0;
#endif
}

void copy_symlink(const fs::path& src, const fs::path& dst) {
    std::error_code ec;
    const fs::path target = fs::read_symlink(src, ec);
    if (ec) {
        throw_ec(ec);
    }
    const auto a = try_stat_nofollow(src);
#ifdef _WIN32
    std::error_code dir_ec;
    const bool dir = fs::is_directory(src, dir_ec);
    if (dir) {
        fs::create_directory_symlink(target, dst, ec);
    } else {
        fs::create_symlink(target, dst, ec);
    }
    if (ec) {
        throw_ec(ec);
    }
#else
    if (::symlink(target.c_str(), dst.c_str()) != 0) {
        throw_last_error();
    }
#endif
    if (a) {
        set_times(dst, a->mtime, a->atime);  // best effort
    }
}

#ifdef _WIN32

void copy_file_exclusive(const fs::path& src, const fs::path& dst, const Attr& a, std::uint64_t chunk,
                         const Checkpoint& checkpoint, const Progress& progress, bool flush) {
    Handle in(
        CreateFileW(src.c_str(), GENERIC_READ, kShareAll, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
    if (!in.valid()) {
        throw_last_error();
    }
    const DWORD attributes = GetFileAttributesW(src.c_str());
    Handle out(
        CreateFileW(dst.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr));
    if (!out.valid()) {
        throw_last_error();
    }
    std::vector<char> buffer(1 << 20);
    std::uint64_t remaining = a.size;
    while (remaining > 0) {
        if (checkpoint) {
            checkpoint();
        }
        std::uint64_t step = chunk == 0 ? remaining : std::min(chunk, remaining);
        while (step > 0) {
            DWORD got = 0;
            const DWORD want = static_cast<DWORD>(std::min<std::uint64_t>(step, buffer.size()));
            if (!ReadFile(in.get(), buffer.data(), want, &got, nullptr)) {
                throw_last_error();
            }
            if (got == 0) {
                remaining = 0;  // the source shrank: the size check reports it
                step = 0;
                break;
            }
            DWORD put = 0;
            if (!WriteFile(out.get(), buffer.data(), got, &put, nullptr) || put != got) {
                throw_last_error();
            }
            step -= got;
            remaining -= got;
            if (progress) {
                progress(got);
            }
        }
    }
    if (flush && !FlushFileBuffers(out.get())) {
        throw_last_error();
    }
    const FILETIME m = file_time_from_stamp(a.mtime);
    const FILETIME at = file_time_from_stamp(a.atime);
    SetFileTime(out.get(), nullptr, &at, &m);
    out.reset();
    if (attributes != INVALID_FILE_ATTRIBUTES) {
        // hidden and read-only, like the source
        SetFileAttributesW(dst.c_str(), attributes & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_READONLY));
    }
}

#else

namespace {

/// copy_file_range, or a read/write loop where the kernel or the file systems don't support it.
/// Returns the bytes copied (0 at the end of the source).
std::uint64_t copy_some(int in, int out, std::uint64_t len, bool& use_kernel, std::vector<char>& buffer) {
#if defined(__linux__)
    if (use_kernel) {
        const ssize_t n = ::copy_file_range(in, nullptr, out, nullptr, static_cast<std::size_t>(len), 0);
        if (n >= 0) {
            return static_cast<std::uint64_t>(n);
        }
        if (errno != EXDEV && errno != EINVAL && errno != ENOSYS && errno != EOPNOTSUPP && errno != ETXTBSY &&
            errno != EBADF && errno != EPERM) {
            throw_last_error();
        }
        use_kernel = false;  // from now on read and write
    }
#else
    use_kernel = false;  // no copy_file_range: read and write
#endif
    if (buffer.empty()) {
        buffer.resize(1 << 18);
    }
    const std::size_t want = static_cast<std::size_t>(std::min<std::uint64_t>(len, buffer.size()));
    const ssize_t got = ::read(in, buffer.data(), want);
    if (got < 0) {
        throw_last_error();
    }
    std::size_t done = 0;
    while (done < static_cast<std::size_t>(got)) {
        const ssize_t put = ::write(out, buffer.data() + done, static_cast<std::size_t>(got) - done);
        if (put < 0) {
            if (errno == EINTR) {
                continue;
            }
            throw_last_error();
        }
        done += static_cast<std::size_t>(put);
    }
    return static_cast<std::uint64_t>(got);
}

}  // namespace

void copy_file_exclusive(const fs::path& src, const fs::path& dst, const Attr& a, std::uint64_t chunk,
                         const Checkpoint& checkpoint, const Progress& progress, bool flush) {
    // O_NONBLOCK: a FIFO swapped in since the stat must not block the open (or the reads)
    Fd in(::open(src.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK));
    if (!in.valid()) {
        throw_last_error();
    }
    struct stat st;
    if (::fstat(in.get(), &st) != 0) {
        throw_last_error();
    }
    if (!S_ISREG(st.st_mode)) {
        throw IoError("Special file skipped (pipe, socket or device).");
    }
    const int status = ::fcntl(in.get(), F_GETFL);
    if (status < 0 || ::fcntl(in.get(), F_SETFL, status & ~O_NONBLOCK) != 0) {
        throw_last_error();
    }
    Fd out(::open(dst.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600));
    if (!out.valid()) {
        throw_last_error();
    }
    bool use_kernel = true;
    std::vector<char> buffer;
    std::uint64_t remaining = a.size;
    while (remaining > 0) {
        if (checkpoint) {
            checkpoint();
        }
        const std::uint64_t len = chunk == 0 ? remaining : std::min(chunk, remaining);
        const std::uint64_t n = copy_some(in.get(), out.get(), len, use_kernel, buffer);
        if (n == 0) {
            break;  // the source shrank: the caller's size check reports it
        }
        remaining -= n;
        if (progress) {
            progress(n);
        }
    }
    // the copy has the source's permissions and times (best effort: the target may not support them)
    (void)::fchmod(out.get(), static_cast<mode_t>(a.mode & 0777));
    const timespec times[2] = {timespec_of(a.atime), timespec_of(a.mtime)};
    (void)::futimens(out.get(), times);
    if (flush && ::fsync(out.get()) != 0) {
        throw_last_error();
    }
    out.close_checked();
}

#endif

// ---- file systems ----

std::optional<std::uint64_t> device_id(const fs::path& p) {
#ifdef _WIN32
    Handle h(CreateFileW(p.c_str(), 0, kShareAll, nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr));
    if (!h.valid()) {
        return std::nullopt;
    }
    BY_HANDLE_FILE_INFORMATION info;
    if (!GetFileInformationByHandle(h.get(), &info)) {
        return std::nullopt;
    }
    return static_cast<std::uint64_t>(info.dwVolumeSerialNumber);
#else
    struct stat st;
    if (::stat(p.c_str(), &st) != 0) {
        return std::nullopt;
    }
    return static_cast<std::uint64_t>(st.st_dev);
#endif
}

std::optional<std::uint64_t> free_space(const fs::path& p) {
#ifdef _WIN32
    ULARGE_INTEGER available;
    if (!GetDiskFreeSpaceExW(p.c_str(), &available, nullptr, nullptr)) {
        return std::nullopt;
    }
    return static_cast<std::uint64_t>(available.QuadPart);
#else
    struct statvfs vfs;
    if (::statvfs(p.c_str(), &vfs) != 0) {
        return std::nullopt;
    }
    return static_cast<std::uint64_t>(vfs.f_bavail) * static_cast<std::uint64_t>(vfs.f_frsize);
#endif
}

bool same_file(const fs::path& a, const fs::path& b) {
    std::error_code ec;
    return fs::equivalent(a, b, ec) && !ec;
}

fs::path real_path(const fs::path& p) {
    std::error_code ec;
    fs::path out = fs::canonical(p, ec);
    if (ec) {
        throw_ec(ec);
    }
    return out;
}

}  // namespace fileem::ops::sys
