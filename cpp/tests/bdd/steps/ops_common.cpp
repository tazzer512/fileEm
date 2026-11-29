// Shared helpers of the file operation steps (see ops_state.h).
#include <algorithm>
#include <chrono>
#include <fstream>
#include <iterator>
#include <set>
#include <stdexcept>
#include <thread>

#include "core/fs_util.h"
#include "ops_state.h"

namespace fileem::bdd {

void fail(const std::string& message) {
    throw std::runtime_error(message);
}

void expect(bool condition, const std::string& message) {
    if (!condition) {
        fail(message);
    }
}

std::string read_all(const opsfs::path& p) {
    std::ifstream in(p, std::ios::binary);
    if (!in) {
        fail("cannot read " + p.string());
    }
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

void write_all(const opsfs::path& p, const std::string& content) {
    std::error_code ec;
    opsfs::create_directories(p.parent_path(), ec);
    std::ofstream out(p, std::ios::binary);
    if (!out) {
        fail("cannot create " + p.string());
    }
    out << content;
    out.close();
    fileem::bdd::hide_dot_names(p);
}

std::string describe(const std::vector<std::string>& items) {
    std::string out;
    for (const auto& i : items) {
        out += out.empty() ? i : "; " + i;
    }
    return out.empty() ? "(none)" : out;
}

std::vector<std::string> temp_files_below(const opsfs::path& root) {
    std::vector<std::string> out;
    std::error_code ec;
    for (opsfs::recursive_directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec)) {
        if (it->path().filename().string().rfind(".fileem-", 0) == 0) {
            out.push_back(it->path().string());
        }
    }
    return out;
}

std::size_t regular_files_below(const opsfs::path& root) {
    std::error_code ec;
    if (!opsfs::exists(root, ec)) {
        return 0;
    }
    std::size_t n = 0;
    for (const auto& e : opsfs::recursive_directory_iterator(root)) {
        if (e.is_regular_file() && e.path().filename().string().rfind(".fileem-", 0) != 0) {
            ++n;
        }
    }
    return n;
}

std::string names_in(const opsfs::path& dir) {
    std::vector<std::string> names;
    for (const auto& e : opsfs::directory_iterator(dir)) {
        names.push_back(fs_util::to_utf8(e.path().filename()));
    }
    std::sort(names.begin(), names.end());
    std::string out;
    for (const auto& n : names) {
        out += out.empty() ? n : ", " + n;
    }
    return out;
}

/// Same names, bytes and modification times below `a` and `b` (within `tolerance_ms`).
void expect_same_tree(const opsfs::path& a, const opsfs::path& b, long long tolerance_ms) {
    expect(opsfs::exists(a), a.string() + " does not exist");
    expect(opsfs::exists(b), b.string() + " does not exist");
    const auto close_enough = [&](const opsfs::path& x, const opsfs::path& y) {
        const auto delta = std::chrono::duration_cast<std::chrono::milliseconds>(opsfs::last_write_time(x) -
                                                                                 opsfs::last_write_time(y));
        return std::abs(delta.count()) <= tolerance_ms;
    };
    expect(close_enough(a, b), "modification times of " + a.string() + " and " + b.string() + " differ");
    if (opsfs::is_directory(a)) {
        expect(opsfs::is_directory(b), b.string() + " is not a folder");
        std::set<std::string> left, right;
        for (const auto& e : opsfs::directory_iterator(a)) {
            left.insert(fs_util::to_utf8(e.path().filename()));
        }
        for (const auto& e : opsfs::directory_iterator(b)) {
            right.insert(fs_util::to_utf8(e.path().filename()));
        }
        expect(left == right, "the folders " + a.string() + " and " + b.string() + " hold different names");
        for (const auto& name : left) {
            expect_same_tree(a / fs_util::from_utf8(name), b / fs_util::from_utf8(name), tolerance_ms);
        }
    } else {
        expect(read_all(a) == read_all(b), a.string() + " and " + b.string() + " differ in content");
    }
}

bool wait_until_true(const std::function<bool()>& condition, std::chrono::milliseconds timeout) {
    const auto end = std::chrono::steady_clock::now() + timeout;
    while (!condition()) {
        if (std::chrono::steady_clock::now() > end) {
            return false;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    return true;
}

std::shared_ptr<ops::ConflictHandler> answering(OpsState& s, const std::string& answer, bool for_all) {
    ops::Resolution r = ops::Resolution::Cancel;
    if (answer == "Replace") {
        r = ops::Resolution::Overwrite;
    } else if (answer == "Skip") {
        r = ops::Resolution::Skip;
    } else if (answer == "Keep both") {
        r = ops::Resolution::KeepBoth;
    } else if (answer != "Cancel") {
        fail("unknown answer \"" + answer + "\"");
    }
    OpsState* state = &s;
    return std::make_shared<ops::FunctionConflictHandler>(
        [state, r, for_all](const opsfs::path&, const opsfs::path& target) {
            const std::lock_guard lock(state->mutex);
            state->asked.push_back(fs_util::to_utf8(target.filename()));
            return ops::Decision{r, for_all};
        });
}

void prepare(World& w, ops::Kind kind, std::vector<opsfs::path> sources, const opsfs::path& target,
             std::shared_ptr<ops::ConflictHandler> handler) {
    OpsState& s = ops_state(w);
    if (!handler) {
        handler = answering(s, "Cancel", false);  // a conflict the scenario didn't expect stops the operation
    }
    // the scenarios name a target that may not exist yet
    if (!target.empty() && kind != ops::Kind::Delete && kind != ops::Kind::Trash) {
        std::error_code ec;
        opsfs::create_directories(target, ec);
    }
    s.asked.clear();
    s.fractions.clear();
    s.hook = nullptr;
    s.files_left_at_flush.clear();
    s.flushed_dirs.clear();
    s.flush_calls = 0;
    s.per_file_flushes = 0;
    s.per_file_flushes_with_source_missing = 0;
    s.op.emplace(kind, std::move(sources), target, std::move(handler));
    s.handle = s.op->handle();
    if (s.force_copy_moves) {
        s.op->force_copy_moves();
    }
    if (s.no_batching) {
        s.op->set_syncer(nullptr);
    }
    if (s.flush_standin) {
        const opsfs::path watch = s.op->handle().sources().empty() ? opsfs::path() : s.op->handle().sources().front();
        s.op->set_syncer([state = &s, watch](const opsfs::path& dir) {
            state->files_left_at_flush.push_back(regular_files_below(watch));
            state->flushed_dirs.push_back(dir);
            ++state->flush_calls;
            return !state->flush_fails;
        });
    }
    if (s.flush_standin || s.no_batching) {
        s.op->set_flusher([state = &s](const opsfs::path& copy, const opsfs::path& source) {
            ++state->per_file_flushes;
            std::error_code ec;
            if (opsfs::symlink_status(source, ec).type() == opsfs::file_type::not_found) {
                ++state->per_file_flushes_with_source_missing;
            }
            ops::durable::flush_file(copy);
        });
    }
    if (s.free_space) {
        const std::uint64_t free = *s.free_space;
        s.op->set_free_space([free](const opsfs::path&) { return std::optional<std::uint64_t>(free); });
    }
    if (s.trash) {
        s.op->set_trash_backend(s.trash);
    }
    OpsState* state = &s;
    s.op->set_progress_listener([state](const ops::Progress& p) {
        {
            const std::lock_guard lock(state->mutex);
            state->fractions.push_back(p.fraction());
        }
        if (state->hook) {
            state->hook(p);
        }
    });
}

void run_now(World& w, ops::Kind kind, std::vector<opsfs::path> sources, const opsfs::path& target,
             std::shared_ptr<ops::ConflictHandler> handler) {
    prepare(w, kind, std::move(sources), target, std::move(handler));
    ops_state(w).op->run();
}

void start_prepared(World& w) {
    OpsState& s = ops_state(w);
    expect(s.op.has_value(), "no operation was prepared");
    s.op->start(*s.jobs);
}

}  // namespace fileem::bdd
