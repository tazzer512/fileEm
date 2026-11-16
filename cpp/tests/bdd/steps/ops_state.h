#pragma once
// The per-scenario state of the file operation steps (spec/features/operations): the operation just
// run or started, what the conflict handler was asked, the stand-ins for flush and Trash, and the
// helpers the step files share. Destroying it (the world clears it before deleting <tmp>) stops
// running operations and gives read-only folders their permissions back.

#include <atomic>
#include <condition_variable>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include "core/dispatcher.h"
#include "core/jobs.h"
#include "ops/durable.h"
#include "ops/file_operation.h"
#include "ops/io_error.h"
#include "ops/trash.h"
#include "steps.h"
#include "world.h"

namespace fileem::bdd {

namespace opsfs = std::filesystem;

/// A Trash that moves into `<root>` instead of the desktop's (the spec's "a test trash"), and counts
/// what it was asked. Nothing here ever reaches the real Trash.
class TestTrash final : public ops::trash::Backend {
public:
    explicit TestTrash(opsfs::path root) : root_(std::move(root)) {}
    bool supported() const override { return true; }
    bool move_all(const std::vector<opsfs::path>& paths) override {
        for (const auto& p : paths) {
            move_one(p);
        }
        return true;
    }
    void move_one(const opsfs::path& p) override {
        const std::lock_guard lock(mutex_);
        ++calls_;
        opsfs::create_directories(root_);
        std::error_code ec;
        opsfs::rename(p, root_ / p.filename(), ec);
        if (ec) {
            throw ops::IoError(ec);
        }
    }
    int calls() const {
        const std::lock_guard lock(mutex_);
        return calls_;
    }
    const opsfs::path& root() const { return root_; }

private:
    opsfs::path root_;
    mutable std::mutex mutex_;
    int calls_ = 0;
};

/// A latch the worker can wait on from inside a progress listener.
struct Gate {
    std::mutex mutex;
    std::condition_variable cv;
    bool reached = false;
    bool released = false;

    void release() {
        {
            const std::lock_guard lock(mutex);
            released = true;
        }
        cv.notify_all();
    }
};

struct OpsState {
    OpsState() : jobs(std::make_unique<Jobs>(dispatcher)) {}
    ~OpsState() {
        if (gate) {
            gate->release();  // never leave a worker blocked when a step failed
        }
        if (handle.valid()) {
            handle.cancel();
        }
        jobs.reset();  // cancels and joins the workers
        for (const auto& [path, perms] : restore) {
            std::error_code ec;
            opsfs::permissions(path, perms, ec);
        }
    }
    OpsState(const OpsState&) = delete;
    OpsState& operator=(const OpsState&) = delete;

    QueueDispatcher dispatcher;
    std::unique_ptr<Jobs> jobs;

    // the operation under way or just finished
    std::optional<ops::FileOperation> op;  // set up, maybe not started yet
    ops::Handle handle;
    std::mutex mutex;                                // asked, progress
    std::vector<std::string> asked;                  // file names of the targets the handler was asked about
    std::vector<double> fractions;                   // every progress report of the last run
    std::function<void(const ops::Progress&)> hook;  // extra work in the progress listener (set before the start)
    std::vector<opsfs::path> restore_dirs;
    std::vector<std::pair<opsfs::path, opsfs::perms>> restore;

    // settings for the next operation
    bool force_copy_moves = false;
    bool no_batching = false;
    std::optional<std::uint64_t> free_space;
    opsfs::path copy_target;
    std::vector<opsfs::path> permission_files;
    std::shared_ptr<TestTrash> trash;
    std::map<opsfs::path, std::uint64_t> identities;  // inode numbers before a move

    // the stand-in flush
    std::vector<std::size_t> files_left_at_flush;
    std::vector<opsfs::path> flushed_dirs;
    int flush_calls = 0;
    int flush_with_source_missing = 0;
    int per_file_flushes = 0;
    int per_file_flushes_with_source_missing = 0;
    opsfs::path flush_watch_root;  // the folder counted at every flush
    bool flush_fails = false;
    bool flush_standin = false;
    std::size_t small_files = 0;

    // archives
    std::vector<opsfs::path> compressed;
    opsfs::path last_target;
    opsfs::path last_zip;
    std::vector<std::string> temp_files_after_stop;
    std::shared_ptr<Gate> gate;
};

inline OpsState& ops_state(World& w) {
    return w.state<OpsState>();
}

/// "a, b, c" -> {"a", "b", "c"}.
inline std::vector<std::string> split_list(const std::string& text) {
    std::vector<std::string> out;
    std::size_t start = 0;
    while (start <= text.size()) {
        const auto comma = text.find(',', start);
        std::string item = text.substr(start, comma == std::string::npos ? std::string::npos : comma - start);
        const auto first = item.find_first_not_of(' ');
        const auto last = item.find_last_not_of(' ');
        if (first != std::string::npos) {
            out.push_back(item.substr(first, last - first + 1));
        }
        if (comma == std::string::npos) {
            break;
        }
        start = comma + 1;
    }
    return out;
}

inline std::vector<opsfs::path> world_paths(World& w, const std::string& list) {
    std::vector<opsfs::path> out;
    for (const auto& item : split_list(list)) {
        out.push_back(w.path(item));
    }
    return out;
}

[[noreturn]] void fail(const std::string& message);
void expect(bool condition, const std::string& message);

std::string read_all(const opsfs::path& p);
void write_all(const opsfs::path& p, const std::string& content);
std::string describe(const std::vector<std::string>& items);
std::vector<std::string> temp_files_below(const opsfs::path& root);
std::size_t regular_files_below(const opsfs::path& root);

/// A conflict handler that answers like the scenario says and remembers what it was asked.
std::shared_ptr<ops::ConflictHandler> answering(OpsState& s, const std::string& answer, bool for_all);

/// Sets up an operation with the scenario's settings (forced copy moves, stand-in flush, Trash,
/// free space, a progress log) but doesn't run it.
void prepare(World& w, ops::Kind kind, std::vector<opsfs::path> sources, const opsfs::path& target,
             std::shared_ptr<ops::ConflictHandler> handler);
/// prepare + run on this thread.
void run_now(World& w, ops::Kind kind, std::vector<opsfs::path> sources, const opsfs::path& target,
             std::shared_ptr<ops::ConflictHandler> handler = nullptr);
/// Starts the prepared operation on its own thread.
void start_prepared(World& w);

/// The names directly in `dir`, sorted, joined with ", ".
std::string names_in(const opsfs::path& dir);
/// Fails unless both folders / files hold the same names, bytes and modification times (within `tolerance_ms`).
void expect_same_tree(const opsfs::path& a, const opsfs::path& b, long long tolerance_ms);

bool wait_until_true(const std::function<bool()>& condition,
                     std::chrono::milliseconds timeout = std::chrono::seconds(10));

}  // namespace fileem::bdd
