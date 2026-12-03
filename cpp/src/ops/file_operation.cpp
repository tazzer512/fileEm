#include "ops/file_operation.h"

#include <algorithm>
#include <limits>
#include <random>
#include <sstream>

#include "core/formats.h"
#include "core/fs_util.h"
#include "ops/durable.h"
#include "ops/operation_impl.h"

#ifndef _WIN32
#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cerrno>
#endif

namespace fileem::ops {

namespace {

std::string hex64(std::uint64_t v) {
    std::ostringstream out;
    out << std::hex << v;
    return out.str();
}

std::uint64_t random_u64() {
    thread_local std::mt19937_64 rng{std::random_device{}()};
    return rng();
}

/// Runs `fn` when the scope ends unless dismissed (cleanup of a temp file on every way out).
template <class Fn>
class Cleanup {
public:
    explicit Cleanup(Fn fn) : fn_(std::move(fn)) {}
    ~Cleanup() {
        if (armed_) {
            fn_();
        }
    }
    Cleanup(const Cleanup&) = delete;
    Cleanup& operator=(const Cleanup&) = delete;
    void dismiss() { armed_ = false; }

private:
    Fn fn_;
    bool armed_ = true;
};

fs::path normalized_source(const fs::path& p) {
    // "dir/" names the folder "dir": drop the trailing separator so filename() works
    if (!p.has_filename() && p.has_relative_path()) {
        return p.parent_path();
    }
    return p;
}

std::vector<fs::path> normalized_sources(const std::vector<fs::path>& in) {
    std::vector<fs::path> out;
    out.reserve(in.size());
    for (const auto& p : in) {
        out.push_back(normalized_source(p));
    }
    return out;
}

}  // namespace

const char* verb(Kind kind) {
    switch (kind) {
        case Kind::Copy:
            return "copy";
        case Kind::Move:
            return "move";
        case Kind::Delete:
            return "delete";
        case Kind::Trash:
            return "trash";
        case Kind::Compress:
            return "compress";
        case Kind::Extract:
        case Kind::ExtractToFolder:
            return "extract";
    }
    return "process";
}

std::shared_ptr<ConflictHandler> always(Resolution r, bool apply_to_all) {
    return std::make_shared<FunctionConflictHandler>(
        [r, apply_to_all](const fs::path&, const fs::path&) { return Decision{r, apply_to_all}; });
}

fs::path temp_sibling(const fs::path& target) {
    const fs::path name = fs_util::from_utf8(".fileem-" + hex64(random_u64()) + ".part");
    return target.parent_path() / name;
}

fs::path displace(const fs::path& p) {
    const fs::path aside = temp_sibling(p);
    sys::rename_noreplace(p, aside);
    return aside;
}

void restore(const std::optional<fs::path>& displaced, const fs::path& original) {
    if (displaced) {
        try {
            sys::rename_noreplace(*displaced, original);
        } catch (const IoError&) {
            // leave it under the temp name rather than lose it
        }
    }
}

// ---- Impl: setup and control ----

Impl::Impl(Kind k, std::vector<fs::path> s, fs::path target, std::shared_ptr<ConflictHandler> c)
    : kind(k),
      sources(std::move(s)),
      target_dir(std::move(target)),
      conflicts(std::move(c)),
      trash_backend(trash::system_backend()) {
    if (durable::batching_available()) {
        syncer = [](const fs::path& dir) { return durable::sync_file_system(dir); };
    }
    free_space = [](const fs::path& p) { return sys::free_space(p); };
    root_check = [](const fs::path& p) { return FileOperation::is_root(p); };
}

void Impl::cancel() {
    {
        const std::lock_guard lock(mu);
        cancelled = true;
        cancel_flag = true;
        if (!started) {
            state = State::Cancelled;  // an operation that never started counts as stopped
            stopped = true;
        }
    }
    stop.request_stop();
    cv.notify_all();
}

void Impl::pause() {
    pause_flag = true;
}

void Impl::resume() {
    {
        const std::lock_guard lock(mu);
        pause_flag = false;
    }
    cv.notify_all();
}

bool Impl::await_stopped(std::chrono::milliseconds timeout) {
    std::unique_lock lock(mu);
    return cv.wait_for(lock, timeout, [this] { return stopped; });
}

Progress Impl::progress() const {
    Progress p;
    p.done_units = done_units;
    p.total_units = total_units;
    p.bytes_done = bytes_done;
    p.bytes_total = bytes_total;
    p.items_done = items_done;
    p.items_total = items_total;
    return p;
}

void Impl::set_message(std::string text) {
    const std::lock_guard lock(data_mu);
    last_message = text;
    message = std::move(text);
}

void Impl::add_error(std::string text) {
    const std::lock_guard lock(data_mu);
    errors.push_back(std::move(text));
}

void Impl::error(const fs::path& p, const IoError& e) {
    add_error(fs_util::to_utf8(p) + ": " + e.what());
}

void Impl::report() {
    if (listener) {
        listener(progress());
    }
}

void Impl::advance(std::uint64_t bytes, std::uint64_t items) {
    done += bytes + items;
    bytes_done += bytes;
    items_done += items;
    done_units = std::min<std::uint64_t>(done, total_units);
    report();
}

/// The worker's checkpoint between items and chunks: stops when cancelled, waits while paused.
void Impl::check_cancel() {
    if (cancel_flag) {
        throw Stopped{};
    }
    if (pause_flag) {
        wait_while_paused();
    }
}

void Impl::wait_while_paused() {
    std::string saved;
    {
        const std::lock_guard lock(data_mu);
        saved = last_message;
        message = "Paused";
    }
    {
        std::unique_lock lock(mu);
        waiting_flag = true;
        cv.wait(lock, [this] { return !pause_flag || cancelled; });
        waiting_flag = false;
    }
    if (cancel_flag) {
        throw Stopped{};
    }
    const std::lock_guard lock(data_mu);
    message = saved;
}

Resolution Impl::resolve(const fs::path& src, const fs::path& dst) {
    if (conflict_for_all) {
        return *conflict_for_all;
    }
    Decision d;
    if (conflicts) {
        d = conflicts->resolve(src, dst, stop.get_token());
    }
    if (d.resolution == Resolution::Cancel) {
        throw Stopped{};
    }
    if (d.apply_to_all) {
        conflict_for_all = d.resolution;
    }
    check_cancel();  // cancelled (or paused) while the question was open
    return d.resolution;
}

// ---- Impl: running ----

void Impl::run() {
    {
        const std::lock_guard lock(mu);
        if (started || cancelled) {
            return;  // a cancelled operation never runs
        }
        started = true;
        state = State::Running;
    }
    bool failed = false;
    try {
        work();
    } catch (const Stopped&) {
        {
            const std::lock_guard lock(mu);
            cancelled = true;
            cancel_flag = true;
        }
        stop.request_stop();
    } catch (const IoError& e) {
        failed = true;
        const std::lock_guard lock(data_mu);
        failure = e.what();
    } catch (const std::exception& e) {
        failed = true;
        const std::lock_guard lock(data_mu);
        failure = e.what();
    } catch (...) {
        failed = true;
        const std::lock_guard lock(data_mu);
        failure = "Unexpected error";
    }
    // moves that completed (also before a cancel or failure) lose their source
    try {
        flush_moves();
    } catch (...) {
        // flush_moves reports per item
    }
    {
        const std::lock_guard lock(mu);
        state = cancelled ? State::Cancelled : failed ? State::Failed : State::Succeeded;
        stopped = true;
    }
    cv.notify_all();
}

void Impl::work() {
    set_message("Preparing\xE2\x80\xA6");
    std::vector<fs::path> work_list;
    for (const auto& src : sources) {
        if (root_check(src)) {
            add_error(fs_util::to_utf8(src) + ": Cannot " + verb(kind) + " a drive or file system root");
        } else {
            work_list.push_back(src);
        }
    }
    const Measure m = measure(work_list);
    bytes_total = m.bytes;
    items_total = m.items;
    total_units = std::max<std::uint64_t>(1, saturating_add(m.bytes, m.items));
    done_units = 0;
    report();
    if (kind == Kind::Trash) {
        trash_all(work_list);
    } else if (kind == Kind::Compress) {
        compress(work_list);
    } else if (kind == Kind::Extract || kind == Kind::ExtractToFolder) {
        for (const auto& zip : work_list) {
            check_cancel();
            try {
                extract(zip);
            } catch (const IoError& e) {
                error(zip, e);
            }
        }
    } else {
        for (const auto& src : work_list) {
            check_cancel();
            // Windows: a watched folder in it can't be moved or deleted
            const auto guard = kind != Kind::Copy && change_guard ? change_guard(src) : nullptr;
            try {
                switch (kind) {
                    case Kind::Copy:
                        copy_top(src);
                        break;
                    case Kind::Move:
                        move_top(src);
                        break;
                    default:
                        delete_tree(src, true);
                        break;
                }
            } catch (const IoError& e) {
                error(src, e);
            }
        }
    }
    done_units = total_units.load();
    bytes_done = bytes_total.load();
    items_done = items_total.load();
    report();
}

// ---- measuring ----

void Impl::counted(std::uint64_t items, std::uint64_t bytes) {
    counted_items += items;
    counted_bytes += bytes;
    const auto now = std::chrono::steady_clock::now();
    if (now - last_count_report > std::chrono::milliseconds(200)) {
        last_count_report = now;
        set_message("Counting\xE2\x80\xA6 " + formats::count(static_cast<std::int64_t>(counted_items)) + " items, " +
                    formats::size(static_cast<std::int64_t>(counted_bytes)));
    }
}

void Impl::tree_size_into(const fs::path& p, Measure& sum) {
    const auto a = sys::try_stat_nofollow(p);
    if (!a) {
        return;  // progress is only an estimate
    }
    if (a->is_directory()) {
        check_cancel();
        sum.items++;
        if (fs_util::is_junction(p)) {
            return;
        }
        std::vector<fs::path> children;
        try {
            children = sys::list_directory(p);
        } catch (const IoError&) {
            return;
        }
        for (const auto& child : children) {
            tree_size_into(child, sum);
        }
        return;
    }
    const std::uint64_t bytes = a->is_regular() ? a->size : 0;
    sum.bytes = saturating_add(sum.bytes, bytes);
    sum.items++;
    counted(1, bytes);
}

Impl::Measure Impl::tree_size(const fs::path& root) {
    Measure sum;
    tree_size_into(root, sum);
    return sum;
}

std::optional<std::uint64_t> Impl::store(const fs::path& p) {
    const fs::path key = fs::absolute(p);
    const auto it = store_cache.find(key);
    if (it != store_cache.end()) {
        return it->second;
    }
    const auto id = sys::device_id(key);
    store_cache[key] = id;
    return id;
}

bool Impl::same_store(const fs::path& src) {
    const fs::path abs = fs::absolute(src);
    const fs::path parent = abs.parent_path();
    if (parent.empty() || parent == abs) {
        return false;
    }
    const auto a = store(parent);
    const auto b = store(target_dir);
    return a && b && *a == *b;
}

bool Impl::is_rename(const fs::path& src) {
    return same_store(src) && !sys::exists_nofollow(target_dir / src.filename());
}

Impl::Measure Impl::measure(const std::vector<fs::path>& work_list) {
    Measure total;
    std::uint64_t new_bytes = 0;
    for (const auto& src : work_list) {
        check_cancel();
        switch (kind) {
            case Kind::Trash:
                total.items += 1;
                break;
            case Kind::Compress: {
                const Measure m = tree_size(src);
                total.bytes = saturating_add(total.bytes, m.bytes);
                total.items += m.items;
                break;
            }
            case Kind::Extract:
            case Kind::ExtractToFolder: {
                // an unreadable archive counts nothing here; extract() reports it
                if (const auto size = archive_size(src)) {
                    total.bytes = saturating_add(total.bytes, size->bytes);
                    total.items += size->entries;
                    new_bytes = saturating_add(new_bytes, size->bytes);
                }
                break;
            }
            case Kind::Delete:
                total.items += tree_size(src).items;
                break;
            case Kind::Copy:
            case Kind::Move:
                if (kind == Kind::Move && is_rename(src)) {
                    total.items += 1;
                } else {
                    const Measure m = tree_size(src);
                    total.bytes = saturating_add(total.bytes, m.bytes);
                    total.items += m.items;
                    if (!sys::exists_nofollow(target_dir / src.filename())) {
                        new_bytes = saturating_add(new_bytes, m.bytes);
                    }
                }
                break;
        }
    }
    if (new_bytes > 0) {
        const auto usable = free_space ? free_space(target_dir) : std::nullopt;
        if (usable && new_bytes > *usable) {
            const auto shown = [](std::uint64_t n) {
                return formats::size(static_cast<std::int64_t>(
                    std::min<std::uint64_t>(n, static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max()))));
            };
            throw IoError("Not enough free space on the destination: " + shown(new_bytes) + " needed, " +
                          shown(*usable) + " available.");
        }
    }
    return total;
}

// ---- copy / move ----

void Impl::copy_top(const fs::path& src) {
    fs::path dest = target_dir / src.filename();
    if (dest == src) {
        dest = fs_util::unique_name(src, true);
    } else if (into_itself(src)) {
        throw IoError("Cannot copy a folder into itself.");
    }
    rename_moves = false;
    transfer(src, dest, false);
}

void Impl::move_top(const fs::path& src) {
    const fs::path dest = target_dir / src.filename();
    if (dest == src) {
        advance(0, 1);
        return;
    }
    if (into_itself(src)) {
        throw IoError("Cannot move a folder into itself.");
    }
    rename_moves = !force_copy_moves && same_store(src);
    transfer(src, dest, true);
}

namespace {

/// `p`'s real path without following `p` itself when it is a link: its parent folders' links are
/// resolved (a copy through a linked parent would otherwise recurse into its own output).
fs::path real_path_no_follow(const fs::path& p) {
    const fs::path abs = fs::absolute(p);
    const fs::path parent = abs.parent_path();
    if (parent.empty() || parent == abs || !abs.has_filename()) {
        return sys::real_path(p);
    }
    return sys::real_path(parent) / abs.filename();
}

}  // namespace

/// Whether the target folder is the folder `src` or lies inside it, also when either path reaches
/// it through a link (lexical checks alone miss that, and the copy would recurse into its own output).
bool Impl::into_itself(const fs::path& src) {
    if (!sys::is_directory_nofollow(src)) {
        return false;
    }
    if (fs_util::is_same_or_inside(target_dir, src)) {
        return true;
    }
    try {
        return fs_util::is_same_or_inside(sys::real_path(target_dir), real_path_no_follow(src));
    } catch (const IoError&) {
        return false;  // the copy itself reports the missing folder
    }
}

void Impl::transfer(const fs::path& src, fs::path dst, bool move) {
    check_cancel();
    const sys::Attr a = sys::stat_nofollow(src);
    bool exists = sys::exists_nofollow(dst);

    if (exists && sys::same_file(src, dst)) {
        if (move) {
            throw IoError("Source and destination are the same item.");
        }
        dst = fs_util::unique_name(dst, true);
        exists = false;
    }

    if (move && rename_moves && !exists) {
        set_message(fs_util::to_utf8(src));
        if (try_rename(src, dst, false)) {
            advance(a.is_directory() ? 0 : a.size, 1);
            return;
        }
        exists = sys::exists_nofollow(dst);
    }

    if ((a.is_directory() || a.is_other()) && fs_util::is_junction(src)) {
        throw IoError("Junctions are not copied (move it within the same drive instead).");
    }
    if (a.is_other()) {
        throw IoError("Special file skipped (pipe, socket or device).");
    }

    if (a.is_directory()) {
        transfer_directory(src, std::move(dst), a, exists, move);
    } else {
        transfer_file(src, std::move(dst), a, exists, move);
    }
}

namespace {

void delete_source_folder(const fs::path& src) {
    try {
        sys::remove_one(src);
    } catch (const IoError& e) {
        if (!e.is(std::errc::directory_not_empty)) {
            throw;
        }
        // something inside was skipped or failed: keep the source folder
    }
}

}  // namespace

void Impl::transfer_directory(const fs::path& src, fs::path dst, const sys::Attr& a, bool exists, bool move) {
    std::optional<fs::path> displaced;
    if (exists && !sys::is_directory_nofollow(dst)) {
        const Resolution r = resolve(src, dst);
        if (r == Resolution::Skip) {
            return;
        }
        if (r == Resolution::KeepBoth) {
            dst = fs_util::unique_name(dst, false);
        } else {
            displaced = displace(dst);
        }
        exists = false;
    }
    if (!exists) {
        try {
            sys::create_directory(dst);
        } catch (const IoError&) {
            restore(displaced, dst);
            throw;
        }
    }
    if (displaced) {
        delete_quietly(*displaced);
    }
    advance(0, 1);
    std::vector<fs::path> children = sys::list_directory(src);
    std::sort(children.begin(), children.end());
    for (const auto& child : children) {
        try {
            transfer(child, dst / child.filename(), move);
        } catch (const IoError& e) {
            error(child, e);
        }
    }
    sys::set_times(dst, a.mtime, a.atime);  // best effort
    if (move) {
        if (!pending.empty()) {
            pending.push_back({src, std::nullopt});  // after its contents, once they are flushed
        } else {
            delete_source_folder(src);
        }
    }
}

void Impl::transfer_file(const fs::path& src, fs::path dst, const sys::Attr& a, bool exists, bool move) {
    if (exists) {
        switch (resolve(src, dst)) {
            case Resolution::Skip:
                advance(a.size, 1);
                return;
            case Resolution::KeepBoth:
                dst = fs_util::unique_name(dst, false);
                exists = false;
                break;
            default:
                break;  // replace, below
        }
    }

    if (move && rename_moves) {
        set_message(fs_util::to_utf8(src));
        std::optional<fs::path> displaced;
        if (exists && sys::is_directory_nofollow(dst)) {
            displaced = displace(dst);
        }
        if (try_rename(src, dst, exists && !displaced)) {
            if (displaced) {
                delete_quietly(*displaced);
            }
            advance(a.size, 1);
            return;
        }
        restore(displaced, dst);
    }

    const bool batch = move && static_cast<bool>(syncer);
    if (a.is_symlink()) {
        copy_symlink_item(src, dst, exists);
    } else {
        copy_file(src, dst, a, exists, move && !batch);  // batched: flushed with the others below
    }
    if (batch) {
        delete_after_flush(src, dst, a.size);
    } else if (move) {
        sys::remove_one(src);
    }
}

/// Queues a moved file's source for deletion once its copy is flushed; flushes full batches.
void Impl::delete_after_flush(const fs::path& src, const fs::path& dst, std::uint64_t size) {
    const auto now = std::chrono::steady_clock::now();
    if (pending.empty()) {
        pending_since = now;
    }
    pending.push_back({src, dst});
    pending_files++;
    pending_bytes += size;
    if (pending_files >= FileOperation::kBatchItems || pending_bytes >= FileOperation::kBatchBytes ||
        now - pending_since >= FileOperation::kBatchTime) {
        flush_moves();
    }
}

/// Makes the queued copies durable, then deletes their sources (folders after their contents). One
/// syncfs for the whole batch; if that fails, every copy is fsynced on its own; a copy that can't
/// be flushed keeps its source. Never throws: problems are reported per item.
void Impl::flush_moves() {
    if (pending.empty()) {
        return;
    }
    std::vector<Pending> batch;
    batch.swap(pending);
    pending_files = 0;
    pending_bytes = 0;
    std::string saved;
    {
        const std::lock_guard lock(data_mu);
        saved = last_message;
        message = "Writing to disk\xE2\x80\xA6";
    }
    bool synced = false;
    try {
        synced = syncer && syncer(target_dir);
    } catch (...) {
        synced = false;
    }
    std::vector<fs::path> unflushed;
    for (const auto& item : batch) {
        try {
            if (!item.dst) {
                const bool blocked = std::any_of(unflushed.begin(), unflushed.end(), [&](const fs::path& u) {
                    return fs_util::is_same_or_inside(u, item.src);
                });
                if (!blocked) {
                    delete_source_folder(item.src);
                }
                continue;
            }
            if (!synced) {
                const auto st = sys::try_stat_nofollow(*item.dst);
                if (!st || !st->is_symlink()) {
                    if (flusher) {
                        flusher(*item.dst, item.src);
                    } else {
                        durable::flush_file(*item.dst);
                    }
                }
            }
            sys::remove_one(item.src);
        } catch (const IoError& e) {
            unflushed.push_back(item.src);
            error(item.src, e);
        }
    }
    const std::lock_guard lock(data_mu);
    message = saved;
}

/// Renames within one file system. False when the rename is impossible and copying should be used
/// instead; errors that copying would not fix (access denied, missing source) are thrown.
bool Impl::try_rename(const fs::path& src, const fs::path& dst, bool replace) {
    try {
        if (replace) {
            sys::rename_replace(src, dst);
        } else {
            sys::rename_noreplace(src, dst);
        }
        return true;
    } catch (const IoError& e) {
        if (e.is(std::errc::permission_denied) || e.is(std::errc::no_such_file_or_directory)) {
            throw;
        }
        return false;
    }
}

void Impl::place(const fs::path& tmp, const fs::path& dst, bool replace) {
    if (replace) {
        sys::rename_replace(tmp, dst);
    } else {
        sys::rename_noreplace(tmp, dst);
    }
}

void Impl::copy_symlink_item(const fs::path& src, const fs::path& dst, bool replace) {
    const fs::path tmp = temp_sibling(dst);
    sys::copy_symlink(src, tmp);
    std::optional<fs::path> displaced;
    try {
        if (replace && sys::is_directory_nofollow(dst)) {
            displaced = displace(dst);
        }
        place(tmp, dst, replace);
    } catch (const IoError&) {
        delete_quietly(tmp);
        restore(displaced, dst);
        throw;
    }
    if (displaced) {
        delete_quietly(*displaced);
    }
    advance(0, 1);
}

void Impl::copy_file(const fs::path& src, const fs::path& dst, const sys::Attr& a, bool replace, bool durable_copy) {
    set_message(fs_util::to_utf8(src));
    const fs::path tmp = temp_sibling(dst);
    Cleanup remove_tmp([this, &tmp] { delete_quietly(tmp); });
    const bool chunked = a.size > FileOperation::kFastCopyLimit;
    // the default flush happens on the copy's own write handle, before it gets the source's attributes
    // (a read-only copy can't be reopened for writing on Windows)
    sys::copy_file_exclusive(src, tmp, a, chunked ? FileOperation::kChunk : 0,
                             chunked ? sys::Checkpoint([this] { check_cancel(); }) : sys::Checkpoint(),
                             [this](std::uint64_t n) { advance(n, 0); }, durable_copy && !flusher);
    if (durable_copy && flusher) {
        flusher(tmp, src);
    }
    const std::uint64_t copied = sys::stat_nofollow(tmp).size;
    if (copied != a.size) {
        throw IoError("Copy is incomplete (" + formats::exact(static_cast<std::int64_t>(copied)) + " of " +
                      formats::exact(static_cast<std::int64_t>(a.size)) +
                      "); the source may have changed during the copy.");
    }
    std::optional<fs::path> displaced;
    if (replace && sys::is_directory_nofollow(dst)) {
        displaced = displace(dst);
    }
    try {
        place(tmp, dst, replace);
    } catch (const IoError&) {
        restore(displaced, dst);
        throw;
    }
    remove_tmp.dismiss();
    if (displaced) {
        delete_quietly(*displaced);
    }
    advance(0, 1);
}

void Impl::delete_quietly(const fs::path& p) {
    try {
        if (sys::is_directory_nofollow(p)) {
            delete_tree(p, false);
        } else if (sys::exists_nofollow(p)) {
            sys::remove_one(p);
        }
    } catch (const IoError&) {
        // best effort cleanup (delete_tree has no checkpoints without progress, so a cancel can't cut it short)
    }
}

// ---- trash ----

void Impl::trash_all(const std::vector<fs::path>& work_list) {
    std::vector<fs::path> present;
    for (const auto& p : work_list) {
        if (sys::exists_nofollow(p)) {
            present.push_back(p);
        } else {
            add_error(fs_util::to_utf8(p) + ": Not found");
            advance(0, 1);
        }
    }
    for (std::size_t i = 0; i < present.size(); i += FileOperation::kTrashBatch) {
        check_cancel();
        const std::size_t end = std::min(present.size(), i + FileOperation::kTrashBatch);
        const std::vector<fs::path> batch(present.begin() + static_cast<std::ptrdiff_t>(i),
                                          present.begin() + static_cast<std::ptrdiff_t>(end));
        set_message(fs_util::to_utf8(batch.front()));
        std::vector<std::shared_ptr<void>> guards;  // Windows: a watched folder in it can't be moved to the Trash
        if (change_guard) {
            for (const auto& p : batch) {
                guards.push_back(change_guard(p));
            }
        }
        if (batch.size() > 1 && trash_backend->move_all(batch)) {
            advance(0, batch.size());
            continue;
        }
        // a single item, or the batch failed part-way: items still present are retried one by one
        // so each failure gets its own error message
        for (const auto& p : batch) {
            check_cancel();
            if (batch.size() == 1 || sys::exists_nofollow(p)) {
                set_message(fs_util::to_utf8(p));
                try {
                    trash_backend->move_one(p);
                } catch (const IoError& e) {
                    error(p, e);
                }
            }
            advance(0, 1);
        }
    }
}

// ---- delete ----

void Impl::delete_tree(const fs::path& root, bool report_progress) {
    sys::Attr attr;
    try {
        attr = sys::stat_nofollow(root);
    } catch (const IoError& e) {
        error(root, e);
        return;
    }
    const auto one = [&](const fs::path& p) {
        try {
            sys::remove_one(p);
        } catch (const IoError& e) {
            if (!e.is(std::errc::directory_not_empty)) {
                error(p, e);  // not empty: a child failed and was reported already
            }
        }
    };
    if (attr.is_directory()) {
        if (report_progress) {
            check_cancel();
        }
        if (fs_util::is_junction(root)) {
            // remove the junction itself, never what it points to; any failure is its own
            try {
                sys::remove_one(root);
            } catch (const IoError& e) {
                error(root, e);
            }
            if (report_progress) {
                advance(0, 1);
            }
            return;
        }
        if (before_listing) {
            before_listing(root);
        }
#ifdef _WIN32
        std::vector<fs::path> children;
        try {
            children = sys::list_directory(root);
        } catch (const IoError& e) {
            error(root, e);
        }
        for (const auto& child : children) {
            delete_tree(child, report_progress);
        }
#else
        // opened without following a link: a folder swapped for a link after the stat is not walked
        const int fd = ::open(root.c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
        if (fd < 0) {
            const std::error_code e = last_error();
            if (e == std::errc::too_many_symbolic_link_levels || e == std::errc::not_a_directory) {
                one(root);  // no longer a folder: removed as what it is now
                if (report_progress) {
                    advance(0, 1);
                }
                return;
            }
            error(root, IoError(e));
        } else {
            try {
                delete_children_at(fd, root, report_progress);
            } catch (...) {
                ::close(fd);
                throw;
            }
            ::close(fd);
        }
#endif
        if (report_progress) {
            check_cancel();
        }
        one(root);
        if (report_progress) {
            advance(0, 1);
        }
        return;
    }
    if (report_progress) {
        check_cancel();
        set_message(fs_util::to_utf8(root));
    }
    one(root);
    if (report_progress) {
        advance(0, 1);
    }
}

#ifndef _WIN32

/// Deletes everything in the open folder `dirfd` (`dir` is its path, for messages): names are read
/// from the descriptor and removed relative to it, folders are opened with O_NOFOLLOW from it.
void Impl::delete_children_at(int dirfd, const fs::path& dir, bool report_progress) {
    std::vector<std::string> names;
    {
        const int listing = ::fcntl(dirfd, F_DUPFD_CLOEXEC, 0);  // fdopendir takes the descriptor over
        if (listing < 0) {
            error(dir, IoError(last_error()));
            return;
        }
        DIR* d = ::fdopendir(listing);
        if (d == nullptr) {
            const std::error_code e = last_error();
            ::close(listing);
            error(dir, IoError(e));
            return;
        }
        for (;;) {
            errno = 0;
            const dirent* entry = ::readdir(d);
            if (entry == nullptr) {
                if (errno != 0) {
                    error(dir, IoError(last_error()));
                }
                break;
            }
            const std::string name = entry->d_name;
            if (name != "." && name != "..") {
                names.push_back(name);
            }
        }
        ::closedir(d);
    }
    for (const auto& name : names) {
        delete_entry_at(dirfd, dir, name, report_progress);
    }
}

void Impl::delete_entry_at(int dirfd, const fs::path& dir, const std::string& name, bool report_progress) {
    const fs::path p = dir / name;
    const auto unlink_entry = [&](int flags) {
        if (::unlinkat(dirfd, name.c_str(), flags) != 0) {
            const std::error_code e = last_error();
            if (e != std::errc::directory_not_empty) {
                error(p, IoError(e));  // not empty: a child failed and was reported already
            }
        }
    };
    struct stat st;
    if (::fstatat(dirfd, name.c_str(), &st, AT_SYMLINK_NOFOLLOW) != 0) {
        error(p, IoError(last_error()));
        return;
    }
    if (S_ISDIR(st.st_mode)) {
        if (report_progress) {
            check_cancel();
        }
        if (before_listing) {
            before_listing(p);
        }
        const int fd = ::openat(dirfd, name.c_str(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
        if (fd < 0) {
            const std::error_code e = last_error();
            if (e == std::errc::too_many_symbolic_link_levels || e == std::errc::not_a_directory) {
                unlink_entry(0);  // swapped for a link or a file since the stat: removed itself, never followed
                if (report_progress) {
                    advance(0, 1);
                }
                return;
            }
            error(p, IoError(e));
        } else {
            try {
                delete_children_at(fd, p, report_progress);
            } catch (...) {
                ::close(fd);
                throw;
            }
            ::close(fd);
        }
        if (report_progress) {
            check_cancel();
        }
        unlink_entry(AT_REMOVEDIR);
        if (report_progress) {
            advance(0, 1);
        }
        return;
    }
    if (report_progress) {
        check_cancel();
        set_message(fs_util::to_utf8(p));
    }
    unlink_entry(0);
    if (report_progress) {
        advance(0, 1);
    }
}

#endif

// ---- Handle ----

Kind Handle::kind() const {
    return impl_->kind;
}
const std::vector<fs::path>& Handle::sources() const {
    return impl_->sources;
}
const fs::path& Handle::target_dir() const {
    return impl_->target_dir;
}
Progress Handle::progress() const {
    return impl_->progress();
}
std::string Handle::message() const {
    const std::lock_guard lock(impl_->data_mu);
    return impl_->message;
}
std::vector<std::string> Handle::errors() const {
    const std::lock_guard lock(impl_->data_mu);
    return impl_->errors;
}
std::optional<fs::path> Handle::result() const {
    const std::lock_guard lock(impl_->data_mu);
    return impl_->result;
}
State Handle::state() const {
    const std::lock_guard lock(impl_->mu);
    return impl_->state;
}
std::string Handle::failure() const {
    const std::lock_guard lock(impl_->data_mu);
    return impl_->failure;
}
bool Handle::is_done() const {
    const State s = state();
    return s == State::Succeeded || s == State::Cancelled || s == State::Failed;
}
bool Handle::is_cancelled() const {
    return impl_->cancel_flag;
}
void Handle::pause() {
    impl_->pause();
}
void Handle::resume() {
    impl_->resume();
}
bool Handle::is_paused() const {
    return impl_->pause_flag;
}
bool Handle::is_waiting_while_paused() const {
    return impl_->waiting_flag;
}
void Handle::cancel() {
    impl_->cancel();
}
bool Handle::await_stopped(std::chrono::milliseconds timeout) const {
    return impl_->await_stopped(timeout);
}

// ---- FileOperation ----

FileOperation::FileOperation(Kind kind, std::vector<fs::path> sources, fs::path target_dir,
                             std::shared_ptr<ConflictHandler> conflicts)
    : impl_(std::make_shared<Impl>(kind, normalized_sources(sources), std::move(target_dir), std::move(conflicts))) {}

Handle FileOperation::handle() const {
    return Handle(impl_);
}

void FileOperation::run() {
    impl_->run();
}

Handle FileOperation::start(Jobs& jobs) {
    auto impl = impl_;
    jobs.operation([impl](std::stop_token token) {
        // cancelling the job (or destroying the Jobs) cancels the operation, also while it is paused
        const std::stop_callback on_stop(token, [impl] { impl->cancel(); });
        impl->run();
    });
    return handle();
}

std::string FileOperation::archive_name(const std::vector<fs::path>& items) {
    if (items.size() != 1) {
        return "Archive.zip";
    }
    std::string name = fs_util::display_name(items[0]);
    const auto dot = name.rfind('.');
    if (dot != std::string::npos && dot > 0 && !sys::is_directory_nofollow(items[0])) {
        name = name.substr(0, dot);
    }
    return name + ".zip";
}

bool FileOperation::is_root(const fs::path& p) {
    fs::path abs = fs::absolute(p).lexically_normal();
#ifdef _WIN32
    // "\\server\share", "\\?\UNC\server\share", "\\?\Volume{...}\": std::filesystem sees a relative part there
    if (is_windows_root_text(fs_util::to_utf8(abs))) {
        return true;
    }
#endif
    if (!abs.has_filename() && abs.has_relative_path()) {
        abs = abs.parent_path();
    }
    return !abs.has_relative_path();
}

bool FileOperation::is_windows_root_text(std::string_view text) {
    std::string s(text);
    std::replace(s.begin(), s.end(), '/', '\\');
    const auto starts = [&](std::string_view prefix) {
        if (s.size() < prefix.size()) {
            return false;
        }
        for (std::size_t i = 0; i < prefix.size(); ++i) {
            const auto lower = [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; };
            if (lower(s[i]) != lower(prefix[i])) {
                return false;
            }
        }
        return true;
    };
    // how many components the root itself has, and where they start
    std::size_t root_parts = 0;
    std::string_view rest;
    if (starts("\\\\?\\UNC\\") || starts("\\\\.\\UNC\\")) {
        rest = std::string_view(s).substr(8);
        root_parts = 2;  // server, share
    } else if (starts("\\\\?\\") || starts("\\\\.\\")) {
        rest = std::string_view(s).substr(4);
        root_parts = 1;  // "C:" or "Volume{...}"
    } else if (starts("\\\\")) {
        rest = std::string_view(s).substr(2);
        root_parts = 2;  // server, share
    } else if (s.size() >= 2 && s[1] == ':' && ((s[0] >= 'a' && s[0] <= 'z') || (s[0] >= 'A' && s[0] <= 'Z'))) {
        rest = std::string_view(s).substr(2);
    } else if (!s.empty() && s[0] == '\\') {
        rest = std::string_view(s).substr(1);
    } else {
        return false;  // relative
    }
    std::size_t depth = 0;
    std::size_t pos = 0;
    while (pos <= rest.size()) {
        const std::size_t end = std::min(rest.find('\\', pos), rest.size());
        const std::string_view part = rest.substr(pos, end - pos);
        if (part == "..") {
            if (depth > root_parts) {
                --depth;  // never above the root itself
            }
        } else if (!part.empty() && part != ".") {
            ++depth;
        }
        pos = end + 1;
    }
    return depth <= root_parts;
}

void FileOperation::force_copy_moves() {
    impl_->force_copy_moves = true;
}
void FileOperation::set_syncer(Syncer syncer) {
    impl_->syncer = std::move(syncer);
}
void FileOperation::set_flusher(Flusher flusher) {
    impl_->flusher = std::move(flusher);
}
void FileOperation::set_trash_backend(std::shared_ptr<trash::Backend> backend) {
    impl_->trash_backend = std::move(backend);
}
void FileOperation::set_free_space(FreeSpace probe) {
    impl_->free_space = std::move(probe);
}
void FileOperation::set_change_guard(ChangeGuard guard) {
    impl_->change_guard = std::move(guard);
}
void FileOperation::set_root_check(std::function<bool(const fs::path&)> check) {
    impl_->root_check = std::move(check);
}
void FileOperation::set_before_listing(std::function<void(const fs::path&)> hook) {
    impl_->before_listing = std::move(hook);
}
void FileOperation::set_progress_listener(std::function<void(const Progress&)> listener) {
    impl_->listener = std::move(listener);
}

}  // namespace fileem::ops
