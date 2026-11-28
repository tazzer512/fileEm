// Steps of spec/features/operations/copy_and_move, conflicts_and_integrity, cross_drive_moves and
// delete_and_trash: the engine is run on the scenario's thread, the scenario's stand-ins (flush,
// Trash, free space, a harmless folder standing in for a drive root) are installed first.
#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <set>

#ifdef _WIN32
#include <cstdlib>
#else
#include <sys/stat.h>
#include <unistd.h>
#endif

#include "core/fs_util.h"
#include "core/os.h"
#include "ops_state.h"

namespace {

namespace fs = std::filesystem;
using namespace fileem;
using namespace fileem::bdd;

const std::string kTempLeft = "no \".fileem-*.part\" file is left";

std::string join_errors(const ops::Handle& h) {
    auto errors = h.errors();
    if (!h.failure().empty()) {
        errors.push_back("failed: " + h.failure());
    }
    return describe(errors);
}

bool mentions(const ops::Handle& h, const std::string& text) {
    for (const auto& e : h.errors()) {
        if (e.find(text) != std::string::npos) {
            return true;
        }
    }
    return h.failure().find(text) != std::string::npos;
}

std::string sorted_list(const std::string& list) {
    auto items = split_list(list);
    std::sort(items.begin(), items.end());
    std::string out;
    for (const auto& n : items) {
        out += out.empty() ? n : ", " + n;
    }
    return out;
}

fs::perms perms_from(const std::string& rwx) {
    expect(rwx.size() == 9, "permissions look like rwxr-x---");
    static const fs::perms bits[9] = {fs::perms::owner_read,  fs::perms::owner_write,  fs::perms::owner_exec,
                                      fs::perms::group_read,  fs::perms::group_write,  fs::perms::group_exec,
                                      fs::perms::others_read, fs::perms::others_write, fs::perms::others_exec};
    fs::perms out = fs::perms::none;
    for (std::size_t i = 0; i < 9; ++i) {
        if (rwx[i] != '-') {
            out |= bits[i];
        }
    }
    return out;
}

void require_posix(const char* what) {
    if (!os::is_posix()) {
        throw SkipScenario{std::string(what) + " are not available on this OS"};
    }
}

// ---- running ----

const Step copy_into("I copy {string} into {string}", [](World& w, const StepArgs& a) {
    run_now(w, ops::Kind::Copy, world_paths(w, a.str(0)), w.path(a.str(1)));
});

const Step copy_into_tmp("I copy {string} into <tmp>", [](World& w, const StepArgs& a) {
    run_now(w, ops::Kind::Copy, world_paths(w, a.str(0)), w.tmp());
});

const Step copy_both("I copy both into {string}", [](World& w, const StepArgs& a) {
    run_now(w, ops::Kind::Copy, ops_state(w).permission_files, w.path(a.str(0)));
});

const Step copy_answering("I copy {string} into {string} answering {string}", [](World& w, const StepArgs& a) {
    run_now(w, ops::Kind::Copy, world_paths(w, a.str(0)), w.path(a.str(1)), answering(ops_state(w), a.str(2), false));
});

const Step copy_them("I copy them into {string} answering {string} for all", [](World& w, const StepArgs& a) {
    OpsState& s = ops_state(w);
    run_now(w, ops::Kind::Copy, s.permission_files, w.path(a.str(0)), answering(s, a.str(1), true));
});

const Step move_into("I move {string} into {string}", [](World& w, const StepArgs& a) {
    OpsState& s = ops_state(w);
    // remember which file is which, to tell a rename from a copy afterwards
    s.identities.clear();
#ifndef _WIN32
    for (const auto& src : world_paths(w, a.str(0))) {
        std::error_code ec;
        if (fs::is_directory(src, ec)) {
            for (const auto& e : fs::recursive_directory_iterator(src)) {
                struct stat st {};
                if (e.is_regular_file() && ::stat(e.path().c_str(), &st) == 0) {
                    s.identities[e.path()] = st.st_ino;
                }
            }
        }
        struct stat st {};
        if (::lstat(src.c_str(), &st) == 0) {
            s.identities[src] = st.st_ino;
        }
    }
#endif
    run_now(w, ops::Kind::Move, world_paths(w, a.str(0)), w.path(a.str(1)));
});

const Step move_answering("I move {string} into {string} answering {string}", [](World& w, const StepArgs& a) {
    run_now(w, ops::Kind::Move, world_paths(w, a.str(0)), w.path(a.str(1)), answering(ops_state(w), a.str(2), false));
});

const Step move_answering_all("I move {string} into {string} answering {string} to every conflict",
                              [](World& w, const StepArgs& a) {
                                  run_now(w, ops::Kind::Move, world_paths(w, a.str(0)), w.path(a.str(1)),
                                          answering(ops_state(w), a.str(2), true));
                              });

const Step copy_cancel_halfway("I copy {string} into {string} answering {string} and cancel halfway",
                               [](World& w, const StepArgs& a) {
                                   OpsState& s = ops_state(w);
                                   prepare(w, ops::Kind::Copy, world_paths(w, a.str(0)), w.path(a.str(1)),
                                           answering(s, a.str(2), false));
                                   ops::Handle h = s.handle;
                                   s.hook = [h](const ops::Progress& p) mutable {
                                       if (p.bytes_done > 0) {
                                           h.cancel();  // after the first chunk
                                       }
                                   };
                                   s.op->run();
                               });

const Step delete_permanently("I delete {string} permanently", [](World& w, const StepArgs& a) {
    run_now(w, ops::Kind::Delete, world_paths(w, a.str(0)), {});
});

const Step trash_item("I move {string} to the Trash", [](World& w, const StepArgs& a) {
    OpsState& s = ops_state(w);
    if (!s.trash) {
        s.trash = std::make_shared<TestTrash>(w.path(".testtrash"));  // never the real Trash
    }
    run_now(w, ops::Kind::Trash, world_paths(w, a.str(0)), {});
});

// ---- results ----

const Step full_progress_no_errors("the operation reports full progress and no errors", [](World& w, const StepArgs&) {
    const ops::Handle h = ops_state(w).handle;
    expect(h.state() == ops::State::Succeeded, "the operation did not succeed: " + join_errors(h));
    expect(h.errors().empty(), "errors: " + join_errors(h));
    const auto p = h.progress();
    expect(p.done_units == p.total_units,
           "progress stopped at " + std::to_string(p.done_units) + " of " + std::to_string(p.total_units));
});

const Step full_progress("the operation reports full progress", [](World& w, const StepArgs&) {
    const auto p = ops_state(w).handle.progress();
    expect(p.done_units == p.total_units,
           "progress stopped at " + std::to_string(p.done_units) + " of " + std::to_string(p.total_units));
});

const Step reports_error("the operation reports an error", [](World& w, const StepArgs&) {
    const ops::Handle h = ops_state(w).handle;
    expect(!h.errors().empty() || h.state() == ops::State::Failed, "the operation reported no error");
});

const Step reports_error_about("the operation reports an error about {string}", [](World& w, const StepArgs& a) {
    const ops::Handle h = ops_state(w).handle;
    expect(mentions(h, a.str(0)), "no error mentions \"" + a.str(0) + "\": " + join_errors(h));
});

const Step errors_mention("the errors mention {string}", [](World& w, const StepArgs& a) {
    const ops::Handle h = ops_state(w).handle;
    expect(mentions(h, a.str(0)), "no error mentions \"" + a.str(0) + "\": " + join_errors(h));
});

const Step progress_reported("the operation reported progress at least {int} times before finishing",
                             [](World& w, const StepArgs& a) {
                                 OpsState& s = ops_state(w);
                                 const std::lock_guard lock(s.mutex);
                                 const long before_the_end = static_cast<long>(s.fractions.size()) - 1;
                                 expect(before_the_end >= a.integer(0), "progress was reported " +
                                                                            std::to_string(before_the_end) +
                                                                            " times before the end");
                             });

const Step operation_cancelled("the operation is cancelled", [](World& w, const StepArgs&) {
    const ops::Handle h = ops_state(w).handle;
    h.await_stopped(std::chrono::seconds(10));  // a cancel from the UI takes a moment to clean up
    expect(h.state() == ops::State::Cancelled, "the operation is not cancelled");
});

const Step fails_into_itself("the operation fails with an error about copying into itself", [](World& w,
                                                                                               const StepArgs&) {
    const ops::Handle h = ops_state(w).handle;
    expect(mentions(h, "into itself"), "no error about copying into itself: " + join_errors(h));
});

const Step fails_still_exists("the operation fails and {string} still exists", [](World& w, const StepArgs& a) {
    const ops::Handle h = ops_state(w).handle;
    expect(!h.errors().empty() || h.state() == ops::State::Failed, "the operation did not fail");
    expect(fs::exists(w.path(a.str(0))), "\"" + a.str(0) + "\" is gone");
});

const Step fails_free_space("the operation fails with an error about free space", [](World& w, const StepArgs&) {
    const ops::Handle h = ops_state(w).handle;
    expect(h.state() == ops::State::Failed && h.failure().find("Not enough free space") != std::string::npos,
           "no free space error: " + join_errors(h));
});

const Step nothing_written("nothing was written to the target", [](World& w, const StepArgs&) {
    const fs::path target = ops_state(w).copy_target;
    expect(!fs::exists(target) || fs::is_empty(target), "the target holds " + names_in(target));
});

const Step no_temp_files(kTempLeft, [](World& w, const StepArgs&) {
    const auto left = temp_files_below(w.tmp());
    expect(left.empty(), "temp files left: " + describe(left));
});

const Step same_tree("{string} has the same files, bytes and modification times as {string}",
                     [](World& w, const StepArgs& a) { expect_same_tree(w.path(a.str(0)), w.path(a.str(1)), 0); });

const Step equals_file("{string} equals {string}", [](World& w, const StepArgs& a) {
    expect(read_all(w.path(a.str(0))) == read_all(w.path(a.str(1))),
           "\"" + a.str(0) + "\" differs from \"" + a.str(1) + "\"");
});

const Step holds_only("{string} holds only {string}", [](World& w, const StepArgs& a) {
    expect(names_in(w.path(a.str(0))) == sorted_list(a.str(1)),
           "\"" + a.str(0) + "\" holds " + names_in(w.path(a.str(0))));
});

const Step holds_names("{string} holds {string}", [](World& w, const StepArgs& a) {
    expect(names_in(w.path(a.str(0))) == sorted_list(a.str(1)),
           "\"" + a.str(0) + "\" holds " + names_in(w.path(a.str(0))));
});

const Step no_folder_created("no folder was created inside {string}", [](World& w, const StepArgs& a) {
    for (const auto& e : fs::directory_iterator(w.path(a.str(0)))) {
        std::error_code ec;
        expect(!fs::is_directory(fs::symlink_status(e.path(), ec)), "a folder was created: " + e.path().string());
    }
});

const Step is_link_to("{string} is a link to {string}", [](World& w, const StepArgs& a) {
    const fs::path p = w.path(a.str(0));
    expect(fs::is_symlink(p), "\"" + a.str(0) + "\" is not a link");
    expect(fs::read_symlink(p) == fs::path(a.str(1)), "\"" + a.str(0) + "\" points to " + fs::read_symlink(p).string());
});

const Step is_link_not_folder("{string} is a link, not a copied folder", [](World& w, const StepArgs& a) {
    expect(fs::is_symlink(w.path(a.str(0))), "\"" + a.str(0) + "\" is not a link");
});

const Step same_identity("{string} has the same file identity as the original {string}",
                         [](World& w, const StepArgs& a) {
                             require_posix("inode numbers");
#ifdef _WIN32
                             (void)w;
                             (void)a;
#else
                             OpsState& s = ops_state(w);
                             const auto it = s.identities.find(w.path(a.str(1)));
                             expect(it != s.identities.end(), "no identity was recorded for \"" + a.str(1) + "\"");
                             struct stat st {};
                             expect(::stat(w.path(a.str(0)).c_str(), &st) == 0, "\"" + a.str(0) + "\" does not exist");
                             expect(st.st_ino == it->second, "\"" + a.str(0) + "\" is a copy, not the moved file");
#endif
                         });

const Step was_asked_once("I was asked once", [](World& w, const StepArgs&) {
    OpsState& s = ops_state(w);
    expect(s.asked.size() == 1, "asked " + std::to_string(s.asked.size()) + " times");
});

const Step was_asked_once_about("I was asked once, about {string}", [](World& w, const StepArgs& a) {
    OpsState& s = ops_state(w);
    expect(s.asked.size() == 1 && s.asked[0] == a.str(0), "asked about: " + describe(s.asked));
});

const Step file_is("{string} is a file containing {string}", [](World& w, const StepArgs& a) {
    const fs::path p = w.path(a.str(0));
    expect(fs::is_regular_file(p), "\"" + a.str(0) + "\" is not a file");
    expect(read_all(p) == a.str(1), "\"" + a.str(0) + "\" holds other text");
});

const Step folder_is("{string} is a folder holding {string}", [](World& w, const StepArgs& a) {
    const fs::path p = w.path(a.str(0));
    expect(fs::is_directory(p), "\"" + a.str(0) + "\" is not a folder");
    expect(names_in(p) == sorted_list(a.str(1)), "\"" + a.str(0) + "\" holds " + names_in(p));
});

// ---- setting up ----

const Step files_exist_in("the files {string} also exist in {string}", [](World& w, const StepArgs& a) {
    OpsState& s = ops_state(w);
    s.permission_files.clear();
    for (const auto& src : world_paths(w, a.str(0))) {
        s.permission_files.push_back(src);  // "them"
        write_all(src, "new " + fs_util::to_utf8(src.filename()));
        write_all(w.path(a.str(1)) / src.filename(), "old " + fs_util::to_utf8(src.filename()));
    }
});

const Step junction("a junction {string} to {string}", [](World& w, const StepArgs& a) {
#ifdef _WIN32
    const fs::path link = w.path(a.str(0));
    const fs::path target = w.path(a.str(1));
    fs::create_directories(link.parent_path());
    // a test helper: mklink /J needs neither elevation nor Developer Mode
    const std::wstring command = L"mklink /J \"" + link.wstring() + L"\" \"" + target.wstring() + L"\" >nul";
    const std::wstring shell = L"cmd.exe /c \"" + command + L"\"";
    if (_wsystem(shell.c_str()) != 0) {
        throw SkipScenario{"the OS refuses junctions"};
    }
#else
    (void)w;
    (void)a;
    throw SkipScenario{"junctions exist only on Windows"};
#endif
});

const Step folder_containing("a folder {string} containing {string}", [](World& w, const StepArgs& a) {
    write_all(w.path(a.str(0)) / fs_util::from_utf8(a.str(1)), "inner");
});

const Step file_cannot_be_read("a file {string} that cannot be read", [](World& w, const StepArgs& a) {
    require_posix("permissions");
    if (os::is_posix()) {
#ifndef _WIN32
        if (::geteuid() == 0) {
            throw SkipScenario{"root can read any file"};
        }
#endif
    }
    const fs::path p = w.path(a.str(0));
    write_all(p, "secret");
    fs::permissions(p, fs::perms::owner_write);
    ops_state(w).restore.emplace_back(p, fs::perms::owner_read | fs::perms::owner_write);
});

const Step file_with_permissions("a file {string} with permissions {string}", [](World& w, const StepArgs& a) {
    require_posix("permissions");
    OpsState& s = ops_state(w);
    const fs::path p = w.path(a.str(0));
    write_all(p, "#!/bin/sh");
    fs::permissions(p, perms_from(a.str(1)));
    s.permission_files.push_back(p);
});

const Step big_file_with_permissions("a file {string} of {int} bytes with permissions {string}",
                                     [](World& w, const StepArgs& a) {
                                         require_posix("permissions");
                                         OpsState& s = ops_state(w);
                                         const fs::path p = w.path(a.str(0));
                                         write_all(p, std::string(static_cast<std::size_t>(a.integer(1)), 'x'));
                                         fs::permissions(p, perms_from(a.str(2)));
                                         s.permission_files.push_back(p);
                                     });

const Step both_have_permissions("both copies have permissions {string}", [](World& w, const StepArgs& a) {
    OpsState& s = ops_state(w);
    const fs::perms want = perms_from(a.str(0));
    for (const auto& src : s.permission_files) {
        const fs::path copy = w.path("dst") / src.filename();
        const fs::perms have = fs::status(copy).permissions() & fs::perms::mask;
        expect(have == want, "\"" + fs_util::to_utf8(copy.filename()) + "\" has other permissions");
    }
});

const Step fifo_and_file("a FIFO {string} and a file {string} containing {string}", [](World& w, const StepArgs& a) {
    require_posix("FIFOs");
#ifndef _WIN32
    const fs::path pipe = w.path(a.str(0));
    fs::create_directories(pipe.parent_path());
    expect(::mkfifo(pipe.c_str(), 0600) == 0, "mkfifo failed");
#endif
    write_all(w.path(a.str(1)), a.str(2));
});

const Step folder_read_only("the folder {string} is read-only", [](World& w, const StepArgs& a) {
    require_posix("permissions");
#ifndef _WIN32
    if (::geteuid() == 0) {
        throw SkipScenario{"root ignores folder permissions"};
    }
#endif
    const fs::path p = w.path(a.str(0));
    fs::permissions(p, fs::perms::owner_read | fs::perms::owner_exec | fs::perms::group_read | fs::perms::group_exec |
                           fs::perms::others_read | fs::perms::others_exec);
    ops_state(w).restore.emplace_back(p, fs::perms::owner_all | fs::perms::group_read | fs::perms::group_exec |
                                             fs::perms::others_read | fs::perms::others_exec);
});

const Step target_drive("a target drive with less free space than {string} needs", [](World& w, const StepArgs& a) {
    OpsState& s = ops_state(w);
    const fs::path src = w.path(a.str(0));
    if (!fs::exists(src)) {
        write_all(src / "data.bin", std::string(100'000, 'd'));
    }
    std::uint64_t needs = 0;
    for (const auto& e : fs::recursive_directory_iterator(src)) {
        if (e.is_regular_file()) {
            needs += e.file_size();
        }
    }
    s.free_space = needs - 1;
    s.copy_target = w.path("target");
    fs::create_directories(s.copy_target);
});

const Step copy_into_target("I copy {string} into the target", [](World& w, const StepArgs& a) {
    run_now(w, ops::Kind::Copy, world_paths(w, a.str(0)), ops_state(w).copy_target);
});

// ---- roots ----

/// The scenario names the real file system root; the engine is run on a harmless folder that the
/// root check is told to treat as one, so nothing real is ever at risk.
void root_refused(World& w, ops::Kind kind, const std::string& what) {
    expect(ops::FileOperation::is_root(fs::path(os::is_windows() ? "C:\\" : "/")),
           "the real root is not recognised as one");
    const fs::path fake = w.path("fakeroot");
    write_all(fake / "inner/keep.txt", "keep");
    OpsState& s = ops_state(w);
    prepare(w, kind, {fake}, kind == ops::Kind::Move ? w.path("elsewhere") : fs::path(), nullptr);
    s.op->set_root_check([fake](const fs::path& p) { return p == fake; });
    fs::create_directories(w.path("elsewhere"));
    if (kind == ops::Kind::Trash) {
        s.trash = std::make_shared<TestTrash>(w.path(".testtrash"));
        s.op->set_trash_backend(s.trash);
    }
    s.op->run();
    expect(mentions(s.handle, "drive or file system root"), what + " was not refused: " + join_errors(s.handle));
    expect(read_all(fake / "inner/keep.txt") == "keep", what + " touched the folder");
    expect(!fs::exists(w.path("elsewhere") / "fakeroot"), what + " moved something");
    expect(!s.trash || s.trash->calls() == 0, what + " reached the Trash");
}

const Step root_move("moving the file system root is refused",
                     [](World& w, const StepArgs&) { root_refused(w, ops::Kind::Move, "moving the root"); });
const Step root_delete("deleting the file system root is refused",
                       [](World& w, const StepArgs&) { root_refused(w, ops::Kind::Delete, "deleting the root"); });
const Step root_trash("trashing the file system root is refused",
                      [](World& w, const StepArgs&) { root_refused(w, ops::Kind::Trash, "trashing the root"); });

const Step real_trash_untouched("the real Trash was not touched", [](World& w, const StepArgs&) {
    const OpsState& s = ops_state(w);
    expect(s.trash && s.trash->calls() == 0, "the Trash was asked to take something");
});

// ---- moves between drives ----

const Step forced_copy("moves are forced to copy as between drives",
                       [](World& w, const StepArgs&) { ops_state(w).force_copy_moves = true; });

const Step small_files("{int} small files in {string}", [](World& w, const StepArgs& a) {
    OpsState& s = ops_state(w);
    const long total = a.integer(0);
    const fs::path root = w.path(a.str(1));
    for (long i = 0; i < total; ++i) {
        const long folder = i / 500;
        write_all(root / ("sub" + std::to_string(folder)) / ("f" + std::to_string(i % 500) + ".txt"),
                  "content " + std::to_string(folder) + "/" + std::to_string(i % 500));
    }
    s.small_files = static_cast<std::size_t>(total);
});

const Step standin_flush("a stand-in flush that records which sources still existed when it ran",
                         [](World& w, const StepArgs&) { ops_state(w).flush_standin = true; });

const Step standin_flush_fails("a stand-in flush that fails", [](World& w, const StepArgs&) {
    OpsState& s = ops_state(w);
    s.flush_standin = true;
    s.flush_fails = true;
});

const Step batching_unavailable("batching is unavailable",
                                [](World& w, const StepArgs&) { ops_state(w).no_batching = true; });

const Step flush_ran("the flush ran {int} times", [](World& w, const StepArgs& a) {
    const OpsState& s = ops_state(w);
    expect(s.flush_calls == a.integer(0), "the flush ran " + std::to_string(s.flush_calls) + " times");
});

const Step flush_before_deletes("at each flush every source of that batch still existed", [](World& w,
                                                                                             const StepArgs&) {
    const OpsState& s = ops_state(w);
    std::vector<std::size_t> expected;
    for (std::size_t left = s.small_files; left > 0; left = left > 1000 ? left - 1000 : 0) {
        expected.push_back(left);
    }
    expect(
        s.files_left_at_flush == expected, "files left at each flush: " + [&] {
            std::string out;
            for (const auto n : s.files_left_at_flush) {
                out += std::to_string(n) + " ";
            }
            return out;
        }());
    for (const auto& dir : s.flushed_dirs) {
        expect(dir == w.path("dst"), "the flush was asked about " + dir.string());
    }
});

const Step gone_and_holds("afterwards {string} does not exist and {string} holds {int} files", [](World& w,
                                                                                                  const StepArgs& a) {
    expect(!fs::exists(w.path(a.str(0))), "\"" + a.str(0) + "\" still exists");
    expect(regular_files_below(w.path(a.str(1))) == static_cast<std::size_t>(a.integer(2)),
           "\"" + a.str(1) + "\" holds " + std::to_string(regular_files_below(w.path(a.str(1)))) + " files");
});

const Step holds_files("{string} holds {int} files", [](World& w, const StepArgs& a) {
    expect(regular_files_below(w.path(a.str(0))) == static_cast<std::size_t>(a.integer(1)),
           "\"" + a.str(0) + "\" holds " + std::to_string(regular_files_below(w.path(a.str(0)))) + " files");
});

const Step every_copy_fsynced("every copy was fsynced before its source was deleted", [](World& w, const StepArgs&) {
    const OpsState& s = ops_state(w);
    expect(s.flush_calls == 1, "the batch flush ran " + std::to_string(s.flush_calls) + " times");
    expect(s.per_file_flushes == 10, "fsynced " + std::to_string(s.per_file_flushes) + " copies");
    expect(s.per_file_flushes_with_source_missing == 0, "a source was gone before its copy was fsynced");
    expect(ops_state(w).handle.errors().empty(), "errors: " + join_errors(ops_state(w).handle));
});

const Step each_copy_flushed("each copy was flushed before its source was deleted", [](World& w, const StepArgs&) {
    const OpsState& s = ops_state(w);
    expect(s.flush_calls == 0, "a batch flush ran");
    expect(s.per_file_flushes == 5, "flushed " + std::to_string(s.per_file_flushes) + " copies");
    expect(s.per_file_flushes_with_source_missing == 0, "a source was gone before its copy was flushed");
    expect(s.handle.errors().empty(), "errors: " + join_errors(s.handle));
});

const Step move_cancel_after("I move {string} into {string} and cancel it after {int} files",
                             [](World& w, const StepArgs& a) {
                                 OpsState& s = ops_state(w);
                                 s.flush_standin = true;
                                 const fs::path source = w.path(a.str(0));
                                 const fs::path target = w.path(a.str(1));
                                 prepare(w, ops::Kind::Move, {source}, target, nullptr);
                                 ops::Handle h = s.handle;
                                 const std::size_t after = static_cast<std::size_t>(a.integer(2));
                                 s.hook = [h, target, source, after](const ops::Progress&) mutable {
                                     if (regular_files_below(target / source.filename()) >= after) {
                                         h.cancel();
                                     }
                                 };
                                 s.op->run();
                             });

const Step flushed_only_finished(
    "the finished copies were flushed and only their sources removed", [](World& w, const StepArgs&) {
        OpsState& s = ops_state(w);
        expect(s.handle.state() == ops::State::Cancelled, "the move was not cancelled");
        const fs::path src = w.path("src");
        const fs::path dst = w.path("dst/src");
        const std::size_t in_src = regular_files_below(src);
        const std::size_t in_dst = regular_files_below(dst);
        expect(in_dst >= 20, "only " + std::to_string(in_dst) + " files were copied");
        expect(in_src > 0 && in_src < s.small_files, std::to_string(in_src) + " files are left at the source");
        expect(in_src + in_dst == s.small_files,
               "files were lost or exist twice: " + std::to_string(in_src) + " + " + std::to_string(in_dst));
        expect(s.flush_calls >= 1, "the finished copies were not flushed");
    });

const Step every_file_somewhere("every file exists in {string} or in {string}, byte for byte", [](World& w,
                                                                                                  const StepArgs& a) {
    const fs::path in_src = w.path(a.str(0));
    const fs::path in_dst = w.path(a.str(1));
    for (long i = 0; i < static_cast<long>(ops_state(w).small_files); ++i) {
        const long folder = i / 500;
        const fs::path rel = fs::path("sub" + std::to_string(folder)) / ("f" + std::to_string(i % 500) + ".txt");
        const fs::path where = fs::exists(in_src / rel) ? in_src / rel : in_dst / rel;
        expect(fs::exists(where), rel.string() + " was lost");
        expect(read_all(where) == "content " + std::to_string(folder) + "/" + std::to_string(i % 500),
               rel.string() + " is damaged");
    }
});

}  // namespace
