#pragma once
// An immutable snapshot of one directory entry, as shown in the file list. Reading it costs one
// attribute call (two for a link: the link and its target); the owner name (a passwd lookup) is
// only looked up when the attribute string or owner() is asked for.

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>

#include "core/file_types.h"
#include "core/formats.h"

namespace fileem {

/// File times from the OS, clamped to what FileTime holds (nanoseconds: 1677 to 2262) instead of
/// overflowing. Pure functions, so both run (and are tested) on every platform.
namespace file_time {
/// POSIX seconds + nanoseconds since 1970.
FileTime from_unix(std::int64_t sec, std::int64_t nsec);
/// Windows FILETIME ticks (100 ns since 1601); 0 means "not set" and gives no time.
std::optional<FileTime> from_windows_ticks(std::uint64_t ticks);
/// The std::filesystem time of `unix_ms` milliseconds since 1970 (for fs::last_write_time). Milliseconds: nanoseconds
/// overflow on the way to MSVC's file clock epoch (1601). MSVC's file clock has no from_sys (clock_cast), libc++ has
/// no clock_cast (its file clock counts from 1970).
std::filesystem::file_time_type to_file_clock(std::int64_t unix_ms);
}  // namespace file_time

class FileEntry {
public:
    /// Reads the attributes of `p` (without following a link; a link shows its target's details,
    /// a broken link its own). Never fails: unreadable entries still get a row.
    static FileEntry read(const std::filesystem::path& p);

    const std::filesystem::path& path() const { return path_; }
    /// The last name of the path as UTF-8, the whole path for a root.
    const std::string& name() const { return name_; }
    bool is_directory() const { return directory_; }
    bool is_symlink() const { return symlink_; }
    /// Size in bytes, -1 for folders and unreadable entries.
    std::int64_t size() const { return size_; }
    const std::optional<FileTime>& modified() const { return modified_; }
    const std::optional<FileTime>& created() const { return created_; }
    const std::optional<FileTime>& accessed() const { return accessed_; }
    bool is_hidden() const { return hidden_; }
    /// Lower-cased, empty for folders, dot files and names without a dot.
    const std::string& extension() const { return extension_; }
    file_types::Category category() const { return category_; }
    /// "PNG Image", "Folder", "Folder link".
    const std::string& type() const { return type_; }

    /// "drwxr-xr-x  owner" on Linux, the DOS flags "RHSAL" on Windows, "" when unreadable.
    /// Built on first use (the owner lookup is most of the cost of a listing) and then kept.
    const std::string& attributes() const;
    /// The owner's name (Linux: the user name, or the number when there is none; Windows: the
    /// account name of the owner); empty when unknown. Always a fresh lookup.
    std::string owner() const;

    /// How many owner lookups were made in this process (a test hook for "stays lazy").
    static std::uint64_t owner_lookups();
    /// Tests: called with the path at the start of every read(), on the reading thread (to see that
    /// a window never reads on the UI thread). nullptr: nothing.
    using ReadObserver = void (*)(const std::filesystem::path&);
    static void set_read_observer_for_tests(ReadObserver observer);

private:
    struct Lazy;
    FileEntry() = default;

    std::filesystem::path path_;
    std::string name_;
    bool directory_ = false;
    bool symlink_ = false;
    std::int64_t size_ = -1;
    std::optional<FileTime> modified_, created_, accessed_;
    bool hidden_ = false;
    std::string extension_;
    file_types::Category category_ = file_types::Category::File;
    std::string type_;
    // raw attributes, so the attribute string can be built later
    bool has_raw_ = false;
    std::uint32_t mode_ = 0;   // POSIX st_mode
    std::uint32_t uid_ = 0;    // POSIX owner
    std::uint32_t flags_ = 0;  // Windows file attributes
    std::shared_ptr<Lazy> lazy_;
};

}  // namespace fileem
