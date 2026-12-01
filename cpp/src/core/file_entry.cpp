#include "core/file_entry.h"

#include <algorithm>
#include <atomic>
#include <limits>
#include <mutex>
#include <unordered_map>

#include "core/fs_util.h"
#include "core/os.h"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <aclapi.h>
#include <windows.h>
#else
#include <fcntl.h>
#include <pwd.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace fileem {

namespace fs = std::filesystem;

struct FileEntry::Lazy {
    std::once_flag once;
    std::string attributes;
};

namespace {

std::atomic<std::uint64_t> g_owner_lookups{0};
std::atomic<FileEntry::ReadObserver> g_read_observer{nullptr};

/// What one attribute call tells.
struct Stat {
    bool directory = false;
    bool symlink = false;
    std::int64_t size = 0;
    std::optional<FileTime> modified, created, accessed;
    std::uint32_t mode = 0;
    std::uint32_t uid = 0;
    std::uint32_t flags = 0;
    bool hidden_attribute = false;  // Windows: the flag decides; elsewhere the name does
};

#ifdef _WIN32

std::optional<FileTime> from_filetime(const FILETIME& ft) {
    return file_time::from_windows_ticks((static_cast<std::uint64_t>(ft.dwHighDateTime) << 32) | ft.dwLowDateTime);
}

void fill(Stat& s, DWORD attributes, const FILETIME& created, const FILETIME& accessed, const FILETIME& written,
          std::uint64_t size) {
    s.flags = attributes;
    s.directory = (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
    s.hidden_attribute = true;
    s.size = static_cast<std::int64_t>(size);
    s.created = from_filetime(created);
    s.accessed = from_filetime(accessed);
    s.modified = from_filetime(written);
}

bool stat_own(const fs::path& p, Stat& out) {
    WIN32_FILE_ATTRIBUTE_DATA d{};
    if (!GetFileAttributesExW(p.c_str(), GetFileExInfoStandard, &d)) {
        return false;
    }
    fill(out, d.dwFileAttributes, d.ftCreationTime, d.ftLastAccessTime, d.ftLastWriteTime,
         (static_cast<std::uint64_t>(d.nFileSizeHigh) << 32) | d.nFileSizeLow);
    if ((d.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0) {
        std::error_code ec;
        out.symlink = fs::is_symlink(fs::symlink_status(p, ec));
    }
    return true;
}

bool stat_target(const fs::path& p, Stat& out) {
    const HANDLE h = CreateFileW(p.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                                 OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        return false;
    }
    BY_HANDLE_FILE_INFORMATION info{};
    const bool ok = GetFileInformationByHandle(h, &info) != 0;
    CloseHandle(h);
    if (!ok) {
        return false;
    }
    fill(out, info.dwFileAttributes, info.ftCreationTime, info.ftLastAccessTime, info.ftLastWriteTime,
         (static_cast<std::uint64_t>(info.nFileSizeHigh) << 32) | info.nFileSizeLow);
    return true;
}

#else

FileTime from_timespec(std::int64_t sec, std::int64_t nsec) {
    return file_time::from_unix(sec, nsec);
}

bool stat_path(const fs::path& p, bool follow, Stat& out) {
#if defined(__linux__)
    struct statx sx {};
    const int flags = (follow ? 0 : AT_SYMLINK_NOFOLLOW) | AT_STATX_SYNC_AS_STAT;
    if (::statx(AT_FDCWD, p.c_str(), flags, STATX_BASIC_STATS | STATX_BTIME, &sx) != 0) {
        return false;
    }
    out.mode = sx.stx_mode;
    out.uid = sx.stx_uid;
    out.size = static_cast<std::int64_t>(sx.stx_size);
    out.modified = from_timespec(sx.stx_mtime.tv_sec, sx.stx_mtime.tv_nsec);
    out.accessed = from_timespec(sx.stx_atime.tv_sec, sx.stx_atime.tv_nsec);
    out.created =
        (sx.stx_mask & STATX_BTIME) != 0 ? from_timespec(sx.stx_btime.tv_sec, sx.stx_btime.tv_nsec) : out.modified;
#else
    struct stat st {};
    if ((follow ? ::stat(p.c_str(), &st) : ::lstat(p.c_str(), &st)) != 0) {
        return false;
    }
    out.mode = st.st_mode;
    out.uid = st.st_uid;
    out.size = static_cast<std::int64_t>(st.st_size);
#if defined(__APPLE__)
    out.modified = from_timespec(st.st_mtimespec.tv_sec, st.st_mtimespec.tv_nsec);
    out.accessed = from_timespec(st.st_atimespec.tv_sec, st.st_atimespec.tv_nsec);
    out.created = from_timespec(st.st_birthtimespec.tv_sec, st.st_birthtimespec.tv_nsec);
#else
    out.modified = from_timespec(st.st_mtime, 0);
    out.accessed = from_timespec(st.st_atime, 0);
    out.created = out.modified;
#endif
#endif
    out.directory = S_ISDIR(out.mode);
    out.symlink = S_ISLNK(out.mode);
    return true;
}

#endif

#ifndef _WIN32
std::string posix_owner(std::uint32_t uid) {
    ++g_owner_lookups;
    // getpwuid_r reads /etc/passwd (or NSS) on every call; a listing shows the same few owners
    static std::mutex mutex;
    static std::unordered_map<std::uint32_t, std::string> cache;
    {
        const std::lock_guard<std::mutex> lock(mutex);
        const auto it = cache.find(uid);
        if (it != cache.end()) {
            return it->second;
        }
    }
    std::string name;
    struct passwd pwd {};
    struct passwd* result = nullptr;
    char buf[4096];
    if (::getpwuid_r(uid, &pwd, buf, sizeof buf, &result) == 0 && result != nullptr && pwd.pw_name != nullptr) {
        name = pwd.pw_name;
    } else {
        name = std::to_string(uid);
    }
    const std::lock_guard<std::mutex> lock(mutex);
    cache[uid] = name;
    return name;
}
#endif

}  // namespace

namespace file_time {

fs::file_time_type to_file_clock(std::int64_t unix_ms) {
    const std::chrono::milliseconds ms(unix_ms);
#if defined(_LIBCPP_VERSION)
    return fs::file_time_type(std::chrono::duration_cast<fs::file_time_type::duration>(ms));
#else
    const std::chrono::sys_time<std::chrono::milliseconds> sys(ms);
    return std::chrono::time_point_cast<fs::file_time_type::duration>(
        std::chrono::clock_cast<fs::file_time_type::clock>(sys));
#endif
}

FileTime from_unix(std::int64_t sec, std::int64_t nsec) {
    using ns = std::chrono::nanoseconds;
    constexpr std::int64_t kMax = std::numeric_limits<std::int64_t>::max();
    constexpr std::int64_t kMin = std::numeric_limits<std::int64_t>::min();
    constexpr std::int64_t kPerSecond = 1'000'000'000;
    // whole seconds first, with a second to spare for the nanoseconds (which stat keeps below 1e9)
    if (sec >= kMax / kPerSecond) {
        return FileTime(ns(kMax));
    }
    if (sec <= kMin / kPerSecond) {
        return FileTime(ns(kMin));
    }
    nsec = std::clamp<std::int64_t>(nsec, -(kPerSecond - 1), kPerSecond - 1);
    return FileTime(ns(sec * kPerSecond + nsec));
}

std::optional<FileTime> from_windows_ticks(std::uint64_t ticks) {
    if (ticks == 0) {
        return std::nullopt;  // never set (and 1601 is no real file time either)
    }
    using ns = std::chrono::nanoseconds;
    constexpr std::int64_t kMax = std::numeric_limits<std::int64_t>::max();
    constexpr std::int64_t kEpochDiff = 116444736000000000LL;  // 1601 to 1970 in 100 ns
    if (ticks > static_cast<std::uint64_t>(kMax)) {
        return FileTime(ns(kMax));
    }
    const std::int64_t since_unix = static_cast<std::int64_t>(ticks) - kEpochDiff;  // no overflow: ticks >= 0
    if (since_unix > kMax / 100) {
        return FileTime(ns(kMax));
    }
    if (since_unix < std::numeric_limits<std::int64_t>::min() / 100) {
        return FileTime(ns(std::numeric_limits<std::int64_t>::min()));
    }
    return FileTime(ns(since_unix * 100));
}

}  // namespace file_time

FileEntry FileEntry::read(const fs::path& p) {
    if (const ReadObserver observer = g_read_observer.load(std::memory_order_relaxed)) {
        observer(p);
    }
    FileEntry e;
    e.path_ = p;
    e.name_ = fs_util::display_name(p);
    e.lazy_ = std::make_shared<Lazy>();

    Stat own;
#ifdef _WIN32
    const bool ok = stat_own(p, own);
#else
    const bool ok = stat_path(p, false, own);
#endif
    if (!ok) {
        e.hidden_ = !e.name_.empty() && e.name_[0] == '.';
    } else {
        Stat shown = own;
        e.symlink_ = own.symlink;
        if (own.symlink) {
            Stat target;
#ifdef _WIN32
            const bool followed = stat_target(p, target);
#else
            const bool followed = stat_path(p, true, target);
#endif
            if (followed) {  // a broken link keeps the link's own attributes
                shown = target;
            }
        }
        e.has_raw_ = true;
        e.directory_ = shown.directory;
        e.size_ = shown.directory ? -1 : shown.size;
        e.modified_ = shown.modified;
        e.created_ = shown.created;
        e.accessed_ = shown.accessed;
        e.mode_ = shown.mode;
        e.uid_ = shown.uid;
        e.flags_ = shown.flags;
        e.hidden_ = shown.hidden_attribute ? (shown.flags & 0x2) != 0 : (!e.name_.empty() && e.name_[0] == '.');
    }
    e.extension_ = file_types::extension(e.name_, e.directory_);
    e.category_ = file_types::category(e.extension_, e.directory_);
    if (e.symlink_ && !e.directory_ && e.category_ == file_types::Category::File) {
        e.category_ = file_types::Category::Link;
    }
    e.type_ = e.symlink_ && e.directory_ ? "Folder link" : file_types::description(e.extension_, e.category_);
    return e;
}

const std::string& FileEntry::attributes() const {
    std::call_once(lazy_->once, [this] {
        std::string& s = lazy_->attributes;
        if (!has_raw_) {
            return;
        }
#ifdef _WIN32
        if ((flags_ & 0x1) != 0)
            s += 'R';
        if ((flags_ & 0x2) != 0)
            s += 'H';
        if ((flags_ & 0x4) != 0)
            s += 'S';
        if ((flags_ & 0x20) != 0)
            s += 'A';
        if (symlink_)
            s += 'L';
#else
        s += symlink_ ? 'l' : directory_ ? 'd' : '-';
        static const std::uint32_t bits[] = {0400, 0200, 0100, 040, 020, 010, 04, 02, 01};
        static const char letters[] = "rwxrwxrwx";
        for (int i = 0; i < 9; ++i) {
            s += (mode_ & bits[i]) != 0 ? letters[i] : '-';
        }
        s += "  ";
        s += posix_owner(uid_);
#endif
    });
    return lazy_->attributes;
}

std::string FileEntry::owner() const {
    if (!has_raw_) {
        return "";
    }
#ifdef _WIN32
    ++g_owner_lookups;
    PSID sid = nullptr;
    PSECURITY_DESCRIPTOR descriptor = nullptr;
    if (GetNamedSecurityInfoW(path_.c_str(), SE_FILE_OBJECT, OWNER_SECURITY_INFORMATION, &sid, nullptr, nullptr,
                              nullptr, &descriptor) != ERROR_SUCCESS) {
        return "";
    }
    std::string result;
    wchar_t name[256];
    wchar_t domain[256];
    DWORD name_len = 256;
    DWORD domain_len = 256;
    SID_NAME_USE use{};
    if (LookupAccountSidW(nullptr, sid, name, &name_len, domain, &domain_len, &use) != 0) {
        result = fs_util::to_utf8(fs::path(std::wstring(name, name_len)));
    }
    LocalFree(descriptor);
    return result;
#else
    return posix_owner(uid_);
#endif
}

std::uint64_t FileEntry::owner_lookups() {
    return g_owner_lookups.load();
}

void FileEntry::set_read_observer_for_tests(ReadObserver observer) {
    g_read_observer.store(observer);
}

}  // namespace fileem
