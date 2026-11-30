#pragma once
// Thin, throwing wrappers over the file system calls the file operations need (and std::filesystem
// does not give): no-follow attributes with nanosecond times, renameat2(RENAME_NOREPLACE), copying
// with metadata into a new file, device ids and free space. Linux and Windows branches; failures
// throw IoError.

#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <vector>

#include "ops/io_error.h"

namespace fileem::ops::sys {

namespace fs = std::filesystem;

struct Stamp {
    std::int64_t sec = 0;
    std::int64_t nsec = 0;
    bool operator==(const Stamp&) const = default;
};

/// What `lstat` says about one directory entry (a link is described, not followed).
struct Attr {
    fs::file_type type = fs::file_type::not_found;
    std::uint64_t size = 0;
    Stamp mtime;
    Stamp atime;
    unsigned mode = 0;  // the nine permission bits (POSIX only)

    bool is_directory() const { return type == fs::file_type::directory; }
    bool is_symlink() const { return type == fs::file_type::symlink; }
    bool is_regular() const { return type == fs::file_type::regular; }
    /// FIFOs, sockets, devices ...
    bool is_other() const {
        return type != fs::file_type::directory && type != fs::file_type::symlink && type != fs::file_type::regular;
    }
};

/// Throws IoError (Not found ...) when the entry cannot be examined.
Attr stat_nofollow(const fs::path& p);
std::optional<Attr> try_stat_nofollow(const fs::path& p);
/// Whether the entry exists, not following a link (a broken link exists).
bool exists_nofollow(const fs::path& p);
bool is_directory_nofollow(const fs::path& p);

/// The entries of a folder (names joined to `dir`), not sorted. Throws IoError when it can't be read.
std::vector<fs::path> list_directory(const fs::path& dir);

void create_directory(const fs::path& p);
/// Creates a new empty file; fails when it exists.
void create_file_exclusive(const fs::path& p);
/// Removes one file, link or empty folder (never follows a link). On Windows a read-only item loses
/// the attribute first.
void remove_one(const fs::path& p);

/// `to` must not exist ("Already exists"); renameat2(RENAME_NOREPLACE) on Linux, MoveFileEx without
/// replacing on Windows, so there is no check-then-rename race.
void rename_noreplace(const fs::path& from, const fs::path& to);
/// Renames, atomically replacing an existing file or link (an existing folder only when empty, and
/// only by a folder).
void rename_replace(const fs::path& from, const fs::path& to);

/// Called with the number of bytes just copied; may throw to stop the copy.
using Progress = std::function<void(std::uint64_t)>;
/// Called before every chunk (the pause / cancel point); may throw to stop the copy.
using Checkpoint = std::function<void()>;

/// Copies the contents of the regular file `src` into the new file `dst` (created exclusively, so an
/// existing one is never touched) and gives it the permissions, modification and access times of `a`.
/// Up to `chunk` bytes per step (0: the whole file in one go); `checkpoint` runs before and `progress`
/// after every step. With `flush` the copy is flushed to disk (fsync / FlushFileBuffers) on its own write
/// handle before it is closed: on Windows a read-only copy can't be opened for writing again. On failure
/// the partly written `dst` is left for the caller to remove.
void copy_file_exclusive(const fs::path& src, const fs::path& dst, const Attr& a, std::uint64_t chunk,
                         const Checkpoint& checkpoint, const Progress& progress, bool flush = false);

/// Creates `dst` as a link with the same target text as `src`, with the link's own times.
void copy_symlink(const fs::path& src, const fs::path& dst);

/// Sets the times of `p` itself (a link is not followed). Best effort: returns false on failure.
bool set_times(const fs::path& p, const Stamp& mtime, const Stamp& atime);

/// An id of the file system holding `p` (links followed); nullopt when unknown.
std::optional<std::uint64_t> device_id(const fs::path& p);
/// Bytes available to this user on the file system holding `p`; nullopt when unknown.
std::optional<std::uint64_t> free_space(const fs::path& p);
/// Whether both paths lead to the same file (links followed).
bool same_file(const fs::path& a, const fs::path& b);
/// The absolute path with every link resolved; throws IoError when it does not exist.
fs::path real_path(const fs::path& p);

}  // namespace fileem::ops::sys
