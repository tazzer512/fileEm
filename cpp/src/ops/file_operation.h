#pragma once
// Copy / move / delete / trash / compress / extract of a list of paths, run on a worker thread
// (port of ops/FileOperation). No Qt: the UI polls a Handle or sets a progress listener.
//
// Progress is in "work units": bytes plus one unit per entry.
//
// Integrity rules (each has a test in tests/unit/file_operation_test.cpp):
//  - Files are written to a hidden temp sibling (".fileem-<random>.part"), size-checked, then renamed
//    into place, so an existing target is only replaced by a complete copy and a failed or cancelled
//    copy never leaves a truncated file behind.
//  - A move between file systems makes the copy durable before the source is deleted, and a source
//    is only deleted after its copy succeeded. On Linux the copies are flushed in batches (one
//    syncfs of the destination per batch, then the batch's sources are deleted), elsewhere per file.
//  - Symbolic links are copied/deleted as links and never followed; Windows junctions are never
//    descended into; special files (FIFOs, devices, sockets) are skipped.
//  - Something displaced by "Replace" (e.g. a folder replaced by a file) is moved aside first and
//    restored if the replacement fails.

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

#include "core/jobs.h"
#include "ops/trash.h"

namespace fileem::ops {

/// Compress zips all sources into one archive in the target folder; Extract unpacks each archive (zip, 7z, rar) into it
/// (a single top-level item lands as itself); ExtractToFolder always unpacks into a folder named
/// after the archive.
enum class Kind { Copy, Move, Delete, Trash, Compress, Extract, ExtractToFolder };

/// "copy", "move", "delete", "trash", "compress", "extract".
const char* verb(Kind kind);

enum class Resolution { Overwrite, Skip, KeepBoth, Cancel };

struct Decision {
    Resolution resolution = Resolution::Cancel;
    bool apply_to_all = false;
};

/// Asked on the worker thread when a target already exists; may block for the user's answer.
class ConflictHandler {
public:
    virtual ~ConflictHandler() = default;
    /// `stop` is requested when the operation is cancelled while the question is open: wake up and
    /// answer Cancel.
    virtual Decision resolve(const std::filesystem::path& source, const std::filesystem::path& target,
                             std::stop_token stop) = 0;
};

/// A ConflictHandler from a function (tests, simple callers).
class FunctionConflictHandler final : public ConflictHandler {
public:
    using Fn = std::function<Decision(const std::filesystem::path&, const std::filesystem::path&)>;
    explicit FunctionConflictHandler(Fn fn) : fn_(std::move(fn)) {}
    Decision resolve(const std::filesystem::path& source, const std::filesystem::path& target,
                     std::stop_token) override {
        return fn_(source, target);
    }

private:
    Fn fn_;
};

/// A handler that answers every conflict with the same resolution.
std::shared_ptr<ConflictHandler> always(Resolution r, bool apply_to_all = false);

enum class State {
    Ready,
    Running,
    Succeeded,
    Cancelled,
    /// The operation as a whole failed (e.g. not enough free space); per-item problems are errors().
    Failed
};

struct Progress {
    std::uint64_t done_units = 0;  // bytes + entries
    std::uint64_t total_units = 1;
    std::uint64_t bytes_done = 0;
    std::uint64_t bytes_total = 0;
    std::uint64_t items_done = 0;
    std::uint64_t items_total = 0;

    /// 0..1
    double fraction() const {
        return total_units == 0 ? 1.0 : static_cast<double>(done_units) / static_cast<double>(total_units);
    }
};

struct Impl;

/// A cheap, copyable view of a running (or finished) operation: progress, pause, resume, cancel.
/// All methods are thread-safe.
class Handle {
public:
    Handle() = default;
    bool valid() const { return impl_ != nullptr; }
    /// Whether both views are of the same operation.
    bool operator==(const Handle& other) const { return impl_ == other.impl_; }

    Kind kind() const;
    const std::vector<std::filesystem::path>& sources() const;
    const std::filesystem::path& target_dir() const;

    Progress progress() const;
    double fraction() const { return progress().fraction(); }
    /// What the worker is doing now: the item being processed, "Counting...", "Paused" ...
    std::string message() const;
    /// One line per item that could not be processed ("<path>: <reason>").
    std::vector<std::string> errors() const;
    /// What COMPRESS / EXTRACT created (nullopt otherwise, or when it failed).
    std::optional<std::filesystem::path> result() const;
    State state() const;
    /// The reason when state() is Failed.
    std::string failure() const;
    bool is_done() const;
    bool is_cancelled() const;

    /// Stops at the next item or chunk (a file under 8 MB being copied is finished first) and waits,
    /// holding no locks on the files, until resume() or cancel().
    void pause();
    void resume();
    bool is_paused() const;
    /// Whether the worker is stopped at a pause point (it may still be finishing a step after pause()).
    bool is_waiting_while_paused() const;
    /// Asks the worker to stop; it cleans up (temp files removed, displaced items restored) first.
    /// An operation that never started counts as stopped at once.
    void cancel();
    /// Waits until the worker has stopped, including the cleanup after a cancel. False on timeout.
    bool await_stopped(std::chrono::milliseconds timeout) const;

private:
    friend class FileOperation;
    explicit Handle(std::shared_ptr<Impl> impl) : impl_(std::move(impl)) {}
    std::shared_ptr<Impl> impl_;
};

class FileOperation {
public:
    /// Files up to this size are copied in one go (fast); bigger ones in chunks for progress and cancel.
    static constexpr std::uint64_t kFastCopyLimit = std::uint64_t{8} << 20;
    static constexpr std::uint64_t kChunk = std::uint64_t{16} << 20;
    static constexpr std::size_t kTrashBatch = 100;
    /// Flush a batch of moved files once it holds this many sources, this many bytes, or has waited this long.
    static constexpr std::size_t kBatchItems = 1000;
    static constexpr std::uint64_t kBatchBytes = std::uint64_t{1} << 30;
    static constexpr std::chrono::seconds kBatchTime{15};

    /// `target_dir` is unused (empty) for Delete and Trash. `conflicts` may be null: a conflict
    /// then cancels the operation.
    FileOperation(Kind kind, std::vector<std::filesystem::path> sources, std::filesystem::path target_dir,
                  std::shared_ptr<ConflictHandler> conflicts = nullptr);

    Handle handle() const;

    /// Runs the operation on the calling thread (tests); returns when it stopped.
    void run();
    /// Runs it on its own thread (Jobs::operation). Cancelling or destroying `jobs` cancels it.
    Handle start(Jobs& jobs);

    /// Name for a new archive: "name.zip" for one item (extension dropped for files), else "Archive.zip".
    static std::string archive_name(const std::vector<std::filesystem::path>& items);
    /// Whether `p` is a drive or file system root (operations refuse to move, delete or trash those).
    static bool is_root(const std::filesystem::path& p);
    /// Whether Windows path text names a root, lexically: "C:\\", "\\\\server\\share", "\\\\?\\UNC\\server\\share",
    /// "\\\\?\\C:\\", "\\\\?\\Volume{...}\\" ('/' counts as '\\'; "." and ".." resolved). Used by is_root on Windows.
    static bool is_windows_root_text(std::string_view text);

    /// Called on the operation's thread before an item is moved, deleted or put in the Trash; what it returns is held
    /// while that item is worked on. The app releases the folder watches there, which block those changes on Windows
    /// (platform::DirWatcher::releaser). Call before run() / start().
    using ChangeGuard = std::function<std::shared_ptr<void>(const std::filesystem::path&)>;
    void set_change_guard(ChangeGuard guard);

    // ---- seams for tests; call before run() / start() ----

    /// Moves copy and delete like moves between drives do (tests can't span two drives).
    void force_copy_moves();
    /// How a batch of moved files is flushed (its argument is the target folder); returns false when
    /// it couldn't. An empty function: no batching, every moved file is fsynced before its source goes.
    using Syncer = std::function<bool(const std::filesystem::path&)>;
    void set_syncer(Syncer syncer);
    /// How one finished copy is flushed to disk (default: fsync / FlushFileBuffers on the copy's own
    /// write handle, or on the placed file after a failed batch flush). `copy` is the
    /// file just written, `source` the file it was copied from, which still exists at that moment.
    using Flusher = std::function<void(const std::filesystem::path& copy, const std::filesystem::path& source)>;
    void set_flusher(Flusher flusher);
    /// Replaces the system Trash (tests must never use the real one).
    void set_trash_backend(std::shared_ptr<trash::Backend> backend);
    /// How many bytes are free where `p` lies (the default asks the file system).
    using FreeSpace = std::function<std::optional<std::uint64_t>(const std::filesystem::path&)>;
    void set_free_space(FreeSpace probe);
    /// What counts as a drive root (the default is is_root); tests name a harmless folder.
    void set_root_check(std::function<bool(const std::filesystem::path&)> check);
    /// Called by Delete with each folder it is about to list, after it checked that it is a folder (tests
    /// swap the folder for a link there).
    void set_before_listing(std::function<void(const std::filesystem::path&)> hook);
    /// Called on the worker thread after every progress change.
    void set_progress_listener(std::function<void(const Progress&)> listener);

private:
    std::shared_ptr<Impl> impl_;
};

}  // namespace fileem::ops
