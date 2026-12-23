#pragma once
// The state and the worker of one file operation (private to the ops library: file_operation.cpp and
// archives.cpp). FileOperation and Handle are thin views over a shared Impl.

#include <atomic>
#include <cstdint>
#include <limits>
#include <condition_variable>
#include <map>
#include <mutex>
#include <set>

#include "ops/file_operation.h"
#include "ops/fs_ops.h"
#include "ops/io_error.h"

namespace fileem::ops {

namespace fs = std::filesystem;

/// Thrown at a checkpoint when the operation was cancelled (never escapes run()).
struct Stopped {};

/// a + b, or the largest value when the sum doesn't fit: sizes declared by an archive are untrusted, and a
/// sum that wraps around would slip past the free-space check.
constexpr std::uint64_t saturating_add(std::uint64_t a, std::uint64_t b) {
    return a > std::numeric_limits<std::uint64_t>::max() - b ? std::numeric_limits<std::uint64_t>::max() : a + b;
}

struct ArchiveSize {
    std::uint64_t bytes = 0;
    std::uint64_t entries = 0;
};

struct Impl {
    Impl(Kind k, std::vector<fs::path> s, fs::path target, std::shared_ptr<ConflictHandler> c);

    // ---- configuration (set before the worker starts) ----
    const Kind kind;
    const std::vector<fs::path> sources;
    const fs::path target_dir;
    std::shared_ptr<ConflictHandler> conflicts;
    bool force_copy_moves = false;
    FileOperation::Syncer syncer;
    FileOperation::Flusher flusher;  // empty: copies flush on their own write handle (durable::flush_file after placing)
    std::shared_ptr<trash::Backend> trash_backend;
    FileOperation::FreeSpace free_space;
    std::function<bool(const fs::path&)> root_check;
    std::function<void(const fs::path&)> before_listing;  // test seam (FileOperation::set_before_listing)
    std::function<void(const Progress&)> listener;
    std::vector<std::string> archive_entries;  // FileOperation::set_archive_entries; empty: the whole archive

    // ---- shared state ----
    mutable std::mutex mu;  // state, flags, the pause wait
    std::condition_variable cv;
    State state = State::Ready;
    bool started = false;
    bool stopped = false;
    bool cancelled = false;
    std::stop_source stop;
    std::atomic<bool> cancel_flag{false};
    std::atomic<bool> pause_flag{false};
    std::atomic<bool> waiting_flag{false};

    mutable std::mutex data_mu;  // message, errors, result, failure
    std::string message;
    std::string failure;
    std::vector<std::string> errors;
    std::optional<fs::path> result;

    std::atomic<std::uint64_t> done_units{0};
    std::atomic<std::uint64_t> total_units{1};
    std::atomic<std::uint64_t> bytes_done{0};
    std::atomic<std::uint64_t> bytes_total{0};
    std::atomic<std::uint64_t> items_done{0};
    std::atomic<std::uint64_t> items_total{0};

    // ---- control (any thread) ----
    void cancel();
    void pause();
    void resume();
    bool await_stopped(std::chrono::milliseconds timeout);
    Progress progress() const;

    // ---- the worker ----
    void run();

    // worker-thread state
    std::optional<Resolution> conflict_for_all;
    /// The current top-level move stays on one file system, so items can simply be renamed.
    bool rename_moves = false;
    std::map<fs::path, std::optional<std::uint64_t>> store_cache;
    struct Pending {
        fs::path src;
        std::optional<fs::path> dst;  // nullopt: a source folder, removed after its contents
    };
    std::vector<Pending> pending;
    std::size_t pending_files = 0;
    std::uint64_t pending_bytes = 0;
    std::chrono::steady_clock::time_point pending_since;
    std::uint64_t done = 0;
    std::uint64_t counted_items = 0;
    std::uint64_t counted_bytes = 0;
    std::chrono::steady_clock::time_point last_count_report;
    std::string last_message;

    void work();
    void flush_pending_at_end();

    // messages, errors, progress
    void set_message(std::string text);
    void add_error(std::string text);
    void error(const fs::path& p, const IoError& e);
    void advance(std::uint64_t bytes, std::uint64_t items);
    void report();
    void check_cancel();
    bool stop_asked() noexcept;
    void wait_while_paused();

    // measuring
    struct Measure {
        std::uint64_t bytes = 0;
        std::uint64_t items = 0;
    };
    Measure measure(const std::vector<fs::path>& work);
    Measure tree_size(const fs::path& root);
    void tree_size_into(const fs::path& p, Measure& sum);
    void counted(std::uint64_t items, std::uint64_t bytes);
    std::optional<std::uint64_t> store(const fs::path& p);
    bool same_store(const fs::path& src);
    bool is_rename(const fs::path& src);

    // copy / move
    void copy_top(const fs::path& src);
    void move_top(const fs::path& src);
    bool into_itself(const fs::path& src);
    void transfer(const fs::path& src, fs::path dst, bool move);
    void transfer_directory(const fs::path& src, fs::path dst, const sys::Attr& a, bool exists, bool move);
    void transfer_file(const fs::path& src, fs::path dst, const sys::Attr& a, bool exists, bool move);
    void delete_after_flush(const fs::path& src, const fs::path& dst, std::uint64_t size);
    void flush_moves();
    bool try_rename(const fs::path& src, const fs::path& dst, bool replace);
    void copy_symlink_item(const fs::path& src, const fs::path& dst, bool replace);
    void copy_file(const fs::path& src, const fs::path& dst, const sys::Attr& a, bool replace, bool durable);
    void place(const fs::path& tmp, const fs::path& dst, bool replace);
    Resolution resolve(const fs::path& src, const fs::path& dst);
    void delete_quietly(const fs::path& p);

    // delete / trash
    void trash_all(const std::vector<fs::path>& work);
    void delete_tree(const fs::path& root, bool report);
    // the POSIX walk below a folder: on descriptors, so a folder swapped for a link is never followed
    void delete_children_at(int dirfd, const fs::path& dir, bool report);
    void delete_entry_at(int dirfd, const fs::path& dir, const std::string& name, bool report);

    // archives (archives.cpp)
    void compress(const std::vector<fs::path>& work);
    void add_to_zip(void* writer, const fs::path& p, const std::string& entry_name);
    /// What an archive declares (bytes, entries) for the free space check; nullopt when it can't be read.
    std::optional<ArchiveSize> archive_size(const fs::path& archive);
    std::optional<ArchiveSize> zip_size(const fs::path& zip);
    void extract(const fs::path& archive);
    void unpack_zip(const fs::path& zip, const fs::path& root);
    void unpack_libarchive(const std::vector<fs::path>& volumes, const fs::path& root, const std::string& archive_name);
    /// The chosen entries (archive_entries) as checked name parts, made once.
    std::vector<std::vector<std::string>> chosen;
    bool chosen_made = false;
    /// Whether entry `name` is extracted: always without a choice; else when it lies in a chosen entry (a name that
    /// isn't a safe path counts by its plain parts, so that prepare_entry reports it).
    bool is_chosen(const std::string& name);
    /// With a choice: how many leading parts of an entry's checked `parts` to leave out (the chosen item's own
    /// folders), or nullopt when it lies in no chosen entry. 0 without a choice.
    std::optional<std::size_t> chosen_depth(const std::vector<std::string>& parts);
    std::optional<fs::path> prepare_entry(const fs::path& root, const std::string& archive_name,
                                          const std::string& name, bool is_dir);
    std::int64_t write_entry(const fs::path& dest, const std::string& name, std::int64_t declared,
                             const std::function<std::int64_t(char*, std::size_t)>& read);
};

/// ".fileem-<random>.part" next to `target`.
fs::path temp_sibling(const fs::path& target);
/// Renames `p` to a hidden sibling so it can be restored if replacing it fails.
fs::path displace(const fs::path& p);
void restore(const std::optional<fs::path>& displaced, const fs::path& original);

}  // namespace fileem::ops
