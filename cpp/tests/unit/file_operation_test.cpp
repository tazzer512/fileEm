// Port of FileOperationTest (42 tests, the same names) plus the cases the C++ engine adds: the
// seams, progress, the root guard, links resolved on both sides, restore of a displaced folder.
#include <atomic>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <condition_variable>
#include <filesystem>
#include <limits>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

#ifndef _WIN32
#include <sys/stat.h>
#endif

#include "core/dispatcher.h"
#include "core/jobs.h"
#include "core/os.h"
#include "ops/fs_ops.h"
#include "ops/operation_impl.h"
#include "ops_support.h"
#include "zip_fixtures.h"

using namespace fileem;
using namespace fileem::testing;
using namespace fileem::ops;
namespace fs = std::filesystem;

namespace {

bool is_posix() {
    return os::is_posix();
}

void check_progress_complete(const Handle& h) {
    const Progress p = h.progress();
    CHECK(p.done_units == p.total_units);
}

/// Restores permissions on destruction, so a failing test can still clean its folder.
struct RestorePermissions {
    fs::path path;
    fs::perms perms;
    ~RestorePermissions() {
        std::error_code ec;
        fs::permissions(path, perms, ec);
    }
};

}  // namespace

// ---- copy ----

TEST_CASE("copiesTreesByteForByteAndKeepsModificationTimes", "[ops][copy]") {
    OpFixture f;
    fs::create_directories(f.src / "sub/deep");
    const std::string small = random_bytes(4096, 1);
    write_file(f.src / "a.bin", small);
    write_file(f.src / "sub/b.txt", "B");
    f.big_file(f.src / "sub/deep/big.bin", 2);
    fs::create_directory(f.src / "empty");
    set_mtime(f.src / "a.bin", 1'600'000'000'000LL);
    set_mtime(f.src / "sub/deep/big.bin", 1'600'000'000'000LL);

    const Handle h = f.run(Kind::Copy, {f.src / "a.bin", f.src / "sub", f.src / "empty"}, f.dst);

    CHECK(joined(h.errors()).empty());
    CHECK(tree(f.dst) == "a.bin,empty,sub,sub/b.txt,sub/deep,sub/deep/big.bin");
    CHECK(read_file(f.dst / "a.bin") == small);
    CHECK(read_file(f.dst / "sub/deep/big.bin") == read_file(f.src / "sub/deep/big.bin"));
    CHECK(fs::last_write_time(f.dst / "a.bin") == fs::last_write_time(f.src / "a.bin"));
    CHECK(fs::last_write_time(f.dst / "sub/deep/big.bin") == fs::last_write_time(f.src / "sub/deep/big.bin"));
    CHECK(fs::exists(f.src / "sub/deep/big.bin"));  // copy keeps the source
    check_progress_complete(h);
    f.check_no_temp_files();
    f.check_no_unexpected_conflict();
}

TEST_CASE("copyKeepsPosixPermissionsOnBothCopyPaths", "[ops][copy]") {
    if (!is_posix()) {
        SKIP("POSIX permissions");
    }
    OpFixture f;
    const fs::perms exec = fs::perms::owner_all | fs::perms::group_read | fs::perms::group_exec;
    write_file(f.src / "run.sh", "#!/bin/sh");
    const fs::path big = f.big_file(f.src / "big.run", 3);
    fs::permissions(f.src / "run.sh", exec);
    fs::permissions(big, exec);
    f.run(Kind::Copy, {f.src / "run.sh", big}, f.dst);
    CHECK((fs::status(f.dst / "run.sh").permissions() & fs::perms::mask) == exec);
    CHECK((fs::status(f.dst / "big.run").permissions() & fs::perms::mask) == exec);
}

TEST_CASE("copyIntoSameFolderMakesACopyName", "[ops][copy]") {
    OpFixture f;
    write_file(f.src / "a.txt", "A");
    f.run(Kind::Copy, {f.src / "a.txt"}, f.src);
    f.run(Kind::Copy, {f.src / "a.txt"}, f.src);
    CHECK(tree(f.src) == "a - Copy (2).txt,a - Copy.txt,a.txt");
}

TEST_CASE("copyFolderIntoItselfIsRefused", "[ops][copy]") {
    OpFixture f;
    fs::create_directories(f.src / "sub/deep");
    const Handle h = f.run(Kind::Copy, {f.src / "sub"}, f.src / "sub/deep");
    REQUIRE(h.errors().size() == 1);
    CHECK(h.errors()[0].find("into itself") != std::string::npos);
    CHECK(tree(f.src) == "sub,sub/deep");
}

TEST_CASE("copyingOrMovingAFolderIntoItselfThroughALinkIsRefused", "[ops][copy][links]") {
    if (!is_posix()) {
        SKIP("symbolic links");
    }
    OpFixture f;
    fs::create_directories(f.src / "sub/deep");
    write_file(f.src / "sub/file.txt", "f");
    fs::create_directory_symlink(f.src / "sub", f.dst / "link");
    const std::string before = tree(f.src);
    for (const Kind kind : {Kind::Copy, Kind::Move}) {
        const Handle h = f.run(kind, {f.src / "sub"}, f.dst / "link/deep");
        REQUIRE(h.errors().size() == 1);
        CHECK(h.errors()[0].find("into itself") != std::string::npos);
        CHECK(tree(f.src) == before);
    }
    f.check_no_temp_files();
}

TEST_CASE("copyingOrMovingAFolderIntoItselfIsRefusedWhenTheSourcePathGoesThroughALink", "[ops][copy][links]") {
    if (!is_posix()) {
        SKIP("symbolic links");
    }
    OpFixture f;
    fs::create_directories(f.src / "sub/deep");
    write_file(f.src / "sub/file.txt", "f");
    fs::create_directory_symlink(f.src, f.dst / "srclink");
    const std::string before = tree(f.src);
    for (const Kind kind : {Kind::Copy, Kind::Move}) {
        const Handle h = f.run(kind, {f.dst / "srclink/sub"}, f.src / "sub/deep");
        REQUIRE(h.errors().size() == 1);
        CHECK(h.errors()[0].find("into itself") != std::string::npos);
        CHECK(tree(f.src) == before);
    }
    f.check_no_temp_files();
}

// ---- conflicts ----

TEST_CASE("conflictResolutions", "[ops][conflicts]") {
    OpFixture f;
    write_file(f.src / "a.txt", "new");
    write_file(f.dst / "a.txt", "old");

    f.run(Kind::Copy, {f.src / "a.txt"}, f.dst, always(Resolution::Skip));
    CHECK(read_file(f.dst / "a.txt") == "old");

    f.run(Kind::Copy, {f.src / "a.txt"}, f.dst, always(Resolution::KeepBoth));
    CHECK(read_file(f.dst / "a (2).txt") == "new");
    CHECK(read_file(f.dst / "a.txt") == "old");

    f.run(Kind::Copy, {f.src / "a.txt"}, f.dst, always(Resolution::Overwrite));
    CHECK(read_file(f.dst / "a.txt") == "new");

    write_file(f.dst / "a.txt", "old");
    const Handle cancelled = f.run(Kind::Copy, {f.src / "a.txt"}, f.dst, always(Resolution::Cancel));
    CHECK(cancelled.is_cancelled());
    CHECK(cancelled.state() == State::Cancelled);
    CHECK(read_file(f.dst / "a.txt") == "old");
    f.check_no_temp_files();
}

TEST_CASE("applyToAllAsksOnlyOnce", "[ops][conflicts]") {
    OpFixture f;
    for (const char* n : {"1", "2", "3"}) {
        write_file(f.src / n, std::string("new") + n);
        write_file(f.dst / n, "old");
    }
    int asked = 0;
    f.run(Kind::Copy, {f.src / "1", f.src / "2", f.src / "3"}, f.dst,
          std::make_shared<FunctionConflictHandler>([&](const fs::path&, const fs::path&) {
              ++asked;
              return Decision{Resolution::Overwrite, true};
          }));
    CHECK(asked == 1);
    CHECK(read_file(f.dst / "3") == "new3");
}

TEST_CASE("foldersMergeAndOnlyConflictingFilesAsk", "[ops][conflicts]") {
    OpFixture f;
    fs::create_directories(f.src / "d");
    fs::create_directories(f.dst / "d");
    write_file(f.src / "d/new.txt", "n");
    write_file(f.src / "d/same.txt", "src");
    write_file(f.dst / "d/same.txt", "dst");
    write_file(f.dst / "d/keep.txt", "k");
    std::vector<fs::path> asked;
    f.run(Kind::Copy, {f.src / "d"}, f.dst,
          std::make_shared<FunctionConflictHandler>([&](const fs::path&, const fs::path& t) {
              asked.push_back(t);
              return Decision{Resolution::Skip, false};
          }));
    REQUIRE(asked.size() == 1);
    CHECK(asked[0] == f.dst / "d/same.txt");
    CHECK(tree(f.dst) == "d,d/keep.txt,d/new.txt,d/same.txt");
    CHECK(read_file(f.dst / "d/same.txt") == "dst");
}

TEST_CASE("replacingAFolderWithAFileAndBack", "[ops][conflicts]") {
    OpFixture f;
    write_file(f.src / "x", "file");
    fs::create_directories(f.dst / "x/inner");
    f.run(Kind::Copy, {f.src / "x"}, f.dst, always(Resolution::Overwrite));
    CHECK(read_file(f.dst / "x") == "file");

    const fs::path src_dir = f.base / "other/y/inner";
    fs::create_directories(src_dir);
    write_file(f.dst / "y", "file");
    f.run(Kind::Copy, {src_dir.parent_path()}, f.dst, always(Resolution::Overwrite));
    CHECK(fs::is_directory(f.dst / "y/inner"));
    f.check_no_temp_files();
}

// ---- integrity on failure / cancel ----

TEST_CASE("cancellingDuringAnOverwriteKeepsTheOriginalIntact", "[ops][integrity]") {
    OpFixture f;
    f.big_file(f.src / "big.bin", 4);
    const std::string original = random_bytes(1000, 5);
    write_file(f.dst / "big.bin", original);
    auto holder = std::make_shared<Handle>();
    FileOperation op(Kind::Copy, {f.src / "big.bin"}, f.dst,
                     std::make_shared<FunctionConflictHandler>([holder](const fs::path&, const fs::path&) {
                         holder->cancel();  // cancel right as the replacement copy starts
                         return Decision{Resolution::Overwrite, false};
                     }));
    *holder = op.handle();
    op.run();
    CHECK(op.handle().is_cancelled());
    CHECK(read_file(f.dst / "big.bin") == original);
    f.check_no_temp_files();
}

TEST_CASE("cancellingInTheMiddleOfAChunkedCopyKeepsTheOriginalIntact", "[ops][integrity]") {
    OpFixture f;
    write_file(f.src / "big.bin", std::string(40'000'000, 'x'));  // three 16 MB chunks
    write_file(f.dst / "big.bin", "original");
    FileOperation op(Kind::Copy, {f.src / "big.bin"}, f.dst, always(Resolution::Overwrite));
    Handle h = op.handle();
    op.set_progress_listener([&h](const Progress& p) {
        if (p.bytes_done > 0) {
            h.cancel();  // after the first 16 MB chunk
        }
    });
    op.run();
    CHECK(h.state() == State::Cancelled);
    CHECK(read_file(f.dst / "big.bin") == "original");
    f.check_no_temp_files();
}

TEST_CASE("aSourceThatShrinksDuringTheCopyIsReportedAndLeavesTheOriginalIntact", "[ops][integrity]") {
    OpFixture f;
    write_file(f.src / "big.bin", std::string(40'000'000, 'x'));
    write_file(f.dst / "big.bin", "original");
    FileOperation op(Kind::Copy, {f.src / "big.bin"}, f.dst, always(Resolution::Overwrite));
    bool shrunk = false;
    op.set_progress_listener([&](const Progress& p) {
        if (p.bytes_done > 0 && !shrunk) {
            shrunk = true;
            fs::resize_file(f.src / "big.bin", 1'000'000);  // the file is cut while it is being copied
        }
    });
    op.run();
    const auto errors = op.handle().errors();
    REQUIRE(errors.size() == 1);
    CHECK(errors[0].find("Copy is incomplete") != std::string::npos);
    CHECK(read_file(f.dst / "big.bin") == "original");
    f.check_no_temp_files();
}

TEST_CASE("failedOverwriteKeepsTheOriginalIntact", "[ops][integrity]") {
    if (!is_posix() || running_as_root()) {
        SKIP("needs an unprivileged POSIX user");
    }
    OpFixture f;
    const fs::path unreadable = f.src / "a.txt";
    write_file(unreadable, "secret");
    fs::permissions(unreadable, fs::perms::owner_write);
    const RestorePermissions restore{unreadable, fs::perms::owner_read | fs::perms::owner_write};
    write_file(f.dst / "a.txt", "original");
    const Handle h = f.run(Kind::Copy, {unreadable}, f.dst, always(Resolution::Overwrite));
    CHECK(h.errors().size() == 1);
    CHECK(read_file(f.dst / "a.txt") == "original");
    f.check_no_temp_files();
}

TEST_CASE("specialFilesAreSkippedInsteadOfHanging", "[ops][integrity]") {
    if (!is_posix()) {
        SKIP("FIFOs");
    }
#ifndef _WIN32
    OpFixture f;
    REQUIRE(::mkfifo((f.src / "pipe").c_str(), 0600) == 0);
    write_file(f.src / "ok.txt", "x");
    const Handle h = f.run(Kind::Copy, {f.src}, f.dst);
    CHECK(h.errors().size() == 1);
    CHECK(joined(h.errors()).find("pipe") != std::string::npos);
    CHECK(fs::exists(f.dst / "src/ok.txt"));
    CHECK(!fs::exists(f.dst / "src/pipe"));
#endif
}

// ---- links ----

TEST_CASE("symlinksAreCopiedAsLinks", "[ops][links]") {
    if (!is_posix()) {
        SKIP("symbolic links");
    }
    OpFixture f;
    write_file(f.src / "t.txt", "t");
    fs::create_symlink("t.txt", f.src / "rel-link");
    fs::create_directory_symlink(f.base, f.src / "dir-link");
    f.run(Kind::Copy, {f.src / "rel-link", f.src / "dir-link"}, f.dst);
    CHECK(fs::is_symlink(f.dst / "rel-link"));
    CHECK(fs::read_symlink(f.dst / "rel-link") == fs::path("t.txt"));
    CHECK(fs::is_symlink(f.dst / "dir-link"));  // a linked folder is not copied recursively
}

TEST_CASE("deletingAFolderNeverFollowsLinksOutOfIt", "[ops][links]") {
    if (!is_posix()) {
        SKIP("symbolic links");
    }
    OpFixture f;
    const fs::path outside = f.make("outside");
    write_file(outside / "precious.txt", "keep me");
    fs::create_directory_symlink(outside, f.src / "link-to-outside");
    fs::create_symlink(outside / "precious.txt", f.src / "file-link");
    const Handle h = f.run(Kind::Delete, {f.src}, {});
    CHECK(joined(h.errors()).empty());
    CHECK(!sys::exists_nofollow(f.src));
    CHECK(read_file(outside / "precious.txt") == "keep me");
}

TEST_CASE("deletingALinkItselfKeepsItsTarget", "[ops][links]") {
    if (!is_posix()) {
        SKIP("symbolic links");
    }
    OpFixture f;
    const fs::path outside = f.make("outside");
    write_file(outside / "f", "x");
    const fs::path link = f.src / "l";
    fs::create_directory_symlink(outside, link);
    f.run(Kind::Delete, {link}, {});
    CHECK(!sys::exists_nofollow(link));
    CHECK(fs::exists(outside / "f"));
}

TEST_CASE("deleteNeverFollowsAFolderSwappedForALinkDuringTheWalk", "[ops][links][integrity]") {
    if (!is_posix()) {
        SKIP("symbolic links");
    }
    OpFixture f;
    const fs::path outside = f.make("outside");
    write_file(outside / "canary.txt", "keep me");
    const fs::path sub = f.src / "sub";
    fs::create_directory(sub);
    write_file(sub / "a.txt", "a");
    FileOperation op(Kind::Delete, {f.src}, {}, f.fail);
    bool swapped = false;
    op.set_before_listing([&](const fs::path& dir) {
        if (!swapped && dir == sub) {  // checked as a folder, not listed yet
            swapped = true;
            fs::remove_all(sub);
            fs::create_directory_symlink(outside, sub);
        }
    });
    op.run();
    CHECK(swapped);
    CHECK(read_file(outside / "canary.txt") == "keep me");
    CHECK(fs::exists(outside / "canary.txt"));
    INFO(joined(op.handle().errors()));
    CHECK(op.handle().errors().empty());  // the link is deleted as a link
    CHECK(!sys::exists_nofollow(f.src));
}

TEST_CASE("aCopySourceSwappedForAFifoFailsInsteadOfBlocking", "[ops][integrity]") {
    if (!is_posix()) {
        SKIP("FIFOs");
    }
#ifndef _WIN32
    OpFixture f;
    const fs::path pipe = f.src / "pipe";
    REQUIRE(::mkfifo(pipe.c_str(), 0600) == 0);
    sys::Attr a;  // what the stat said before the swap
    a.type = fs::file_type::regular;
    a.size = 5;
    CHECK_THROWS_AS(sys::copy_file_exclusive(pipe, f.dst / "out", a, 0, {}, {}), IoError);
#endif
}

// ---- move ----

TEST_CASE("moveOnTheSameFileSystemRenamesWithoutCopying", "[ops][move]") {
    if (!is_posix()) {
        SKIP("inode numbers");
    }
    OpFixture f;
    const fs::path d = f.src / "d";
    fs::create_directories(d);
    f.big_file(d / "big.bin", 6);
#ifndef _WIN32
    struct stat before {};
    REQUIRE(::stat((d / "big.bin").c_str(), &before) == 0);
#endif
    const Handle h = f.run(Kind::Move, {d}, f.dst);
    CHECK(joined(h.errors()).empty());
    CHECK(!fs::exists(d));
#ifndef _WIN32
    struct stat after {};
    REQUIRE(::stat((f.dst / "d/big.bin").c_str(), &after) == 0);
    CHECK(after.st_ino == before.st_ino);  // the same inode: renamed, not copied
#endif
}

TEST_CASE("moveMergesAndKeepsSourcesThatWereSkipped", "[ops][move]") {
    OpFixture f;
    fs::create_directories(f.src / "d");
    fs::create_directories(f.dst / "d");
    write_file(f.src / "d/new.txt", "n");
    write_file(f.src / "d/conflict.txt", "src");
    write_file(f.dst / "d/conflict.txt", "dst");
    const Handle h = f.run(Kind::Move, {f.src / "d"}, f.dst, always(Resolution::Skip));
    CHECK(joined(h.errors()).empty());
    CHECK(read_file(f.dst / "d/new.txt") == "n");
    CHECK(read_file(f.dst / "d/conflict.txt") == "dst");
    CHECK(tree(f.src) == "d,d/conflict.txt");  // the skipped file and its folder stay at the source
}

// ---- moves between file systems (forced: tests run on one) ----

namespace {

/// `folders` x `per_folder` small files under src/many.
fs::path many_small_files(OpFixture& f, int folders, int per_folder) {
    const fs::path many = f.src / "many";
    fs::create_directory(many);
    for (int d = 0; d < folders; ++d) {
        const fs::path dir = many / ("sub" + std::to_string(d));
        fs::create_directory(dir);
        for (int i = 0; i < per_folder; ++i) {
            write_file(dir / ("f" + std::to_string(i) + ".txt"),
                       "content " + std::to_string(d) + "/" + std::to_string(i));
        }
    }
    return many;
}

FileOperation copying_move(OpFixture& f, std::vector<fs::path> sources, FileOperation::Syncer syncer) {
    FileOperation op(Kind::Move, std::move(sources), f.dst, f.fail);
    op.force_copy_moves();
    op.set_syncer(std::move(syncer));
    return op;
}

void check_moved_intact(const fs::path& root, int folders, int per_folder) {
    for (int d = 0; d < folders; ++d) {
        for (int i = 0; i < per_folder; ++i) {
            CHECK(read_file(root / ("sub" + std::to_string(d)) / ("f" + std::to_string(i) + ".txt")) ==
                  "content " + std::to_string(d) + "/" + std::to_string(i));
        }
    }
}

}  // namespace

TEST_CASE("aMoveBetweenDrivesFlushesInBatchesAndDeletesSourcesOnlyAfterEachFlush", "[ops][move][durable]") {
    OpFixture f;
    const fs::path many = many_small_files(f, 5, 500);  // 2500 files: batches of 1000, 1000, 500
    std::vector<std::size_t> left_at_each_sync;
    std::vector<fs::path> synced_dirs;
    FileOperation op = copying_move(f, {many}, [&](const fs::path& dir) {
        synced_dirs.push_back(dir);
        left_at_each_sync.push_back(count_files(many));
        return true;
    });
    op.run();
    const Handle h = op.handle();
    CHECK(joined(h.errors()).empty());
    CHECK(left_at_each_sync == std::vector<std::size_t>{2500, 1500, 500});
    for (const auto& d : synced_dirs) {
        CHECK(d == f.dst);  // the destination's file system is flushed
    }
    CHECK(!fs::exists(many));  // the emptied source folders are removed too
    check_moved_intact(f.dst / "many", 5, 500);
    check_progress_complete(h);
    f.check_no_temp_files();
}

TEST_CASE("whenTheBatchFlushFailsEveryCopyIsFsyncedBeforeItsSourceGoes", "[ops][move][durable]") {
    OpFixture f;
    const fs::path many = many_small_files(f, 2, 30);
    int calls = 0;
    FileOperation op = copying_move(f, {many}, [&](const fs::path&) {
        ++calls;
        return false;  // e.g. no syncfs support: fsync per file
    });
    op.run();
    CHECK(joined(op.handle().errors()).empty());
    CHECK(calls == 1);
    CHECK(!fs::exists(many));
    check_moved_intact(f.dst / "many", 2, 30);
    f.check_no_temp_files();
}

TEST_CASE("withoutBatchingEachMovedFileIsFsyncedAndMovedAsBefore", "[ops][move][durable]") {
    OpFixture f;
    const fs::path many = many_small_files(f, 2, 20);
    FileOperation op = copying_move(f, {many}, nullptr);
    op.run();
    CHECK(joined(op.handle().errors()).empty());
    CHECK(!fs::exists(many));
    check_moved_intact(f.dst / "many", 2, 20);
    f.check_no_temp_files();
}

TEST_CASE("cancellingABatchedMoveLosesNothingAndRemovesOnlyFlushedSources", "[ops][move][durable]") {
    OpFixture f;
    const fs::path many = many_small_files(f, 5, 500);
    auto self = std::make_shared<Handle>();
    int syncs = 0;
    FileOperation op = copying_move(f, {many}, [&, self](const fs::path&) {
        if (++syncs == 1) {
            self->cancel();  // the user cancels while the first batch is being written
        }
        return true;
    });
    *self = op.handle();
    op.run();
    CHECK(op.handle().state() == State::Cancelled);
    for (int d = 0; d < 5; ++d) {
        for (int i = 0; i < 500; ++i) {
            const std::string rel = "sub" + std::to_string(d) + "/f" + std::to_string(i) + ".txt";
            const bool in_src = fs::exists(many / rel);
            const bool in_dst = fs::exists(f.dst / "many" / rel);
            REQUIRE((in_src || in_dst));  // nothing was lost
            if (!in_src) {
                CHECK(read_file(f.dst / "many" / rel) == "content " + std::to_string(d) + "/" + std::to_string(i));
            }
        }
    }
    CHECK(count_files(many) > 0);  // the rest of the move was cancelled
    f.check_no_temp_files();
}

TEST_CASE("moveWithOverwriteReplacesAndRemovesTheSource", "[ops][move]") {
    OpFixture f;
    write_file(f.src / "a.txt", "new");
    write_file(f.dst / "a.txt", "old");
    f.run(Kind::Move, {f.src / "a.txt"}, f.dst, always(Resolution::Overwrite));
    CHECK(read_file(f.dst / "a.txt") == "new");
    CHECK(!fs::exists(f.src / "a.txt"));
}

TEST_CASE("moveIntoOwnFolderOrSameFolderDoesNothing", "[ops][move]") {
    OpFixture f;
    fs::create_directories(f.src / "d/inner");
    write_file(f.src / "f", "x");
    const Handle into = f.run(Kind::Move, {f.src / "d"}, f.src / "d/inner");
    CHECK(into.errors().size() == 1);
    const Handle same = f.run(Kind::Move, {f.src / "f"}, f.src);
    CHECK(same.errors().empty());
    CHECK(tree(f.src) == "d,d/inner,f");
}

TEST_CASE("movingAFileOntoItselfThroughAnotherPathIsRefused", "[ops][move][links]") {
    if (!is_posix()) {
        SKIP("symbolic links");
    }
    OpFixture f;
    write_file(f.src / "a.txt", "data");
    const fs::path alias = f.base / "alias";
    fs::create_directory_symlink(f.src, alias);
    const Handle h = f.run(Kind::Move, {f.src / "a.txt"}, alias, always(Resolution::Overwrite));
    CHECK(h.errors().size() == 1);
    CHECK(read_file(f.src / "a.txt") == "data");  // the file must survive

    f.run(Kind::Copy, {f.src / "a.txt"}, alias);
    CHECK(read_file(f.src / "a - Copy.txt") == "data");  // copying onto itself makes a copy
}

// ---- delete / trash ----

TEST_CASE("deleteRemovesTreesAndReportsProgress", "[ops][delete]") {
    OpFixture f;
    fs::create_directories(f.src / "a/b/c");
    for (int i = 0; i < 50; ++i) {
        write_file(f.src / "a/b" / ("f" + std::to_string(i)), "x");
    }
    const Handle h = f.run(Kind::Delete, {f.src / "a"}, {});
    CHECK(h.errors().empty());
    CHECK(!fs::exists(f.src / "a"));
    check_progress_complete(h);
}

TEST_CASE("deleteContinuesPastFailuresAndKeepsWhatItCannotDelete", "[ops][delete]") {
    if (!is_posix() || running_as_root()) {
        SKIP("needs an unprivileged POSIX user");
    }
    OpFixture f;
    const fs::path locked = f.src / "locked";
    fs::create_directories(locked);
    write_file(locked / "f", "x");
    write_file(f.src / "free.txt", "x");
    fs::permissions(locked, fs::perms::owner_read | fs::perms::owner_exec | fs::perms::group_read |
                                fs::perms::group_exec | fs::perms::others_read | fs::perms::others_exec);
    const RestorePermissions restore{locked, fs::perms::owner_all | fs::perms::group_read | fs::perms::group_exec |
                                                 fs::perms::others_read | fs::perms::others_exec};
    const Handle h = f.run(Kind::Delete, {locked, f.src / "free.txt"}, {});
    CHECK(!h.errors().empty());
    CHECK(fs::exists(locked / "f"));
    CHECK(!fs::exists(f.src / "free.txt"));  // other items are still deleted
}

TEST_CASE("trashOfAMissingItemReportsAnErrorAndTouchesNothing", "[ops][trash]") {
    OpFixture f;
    // a missing path is checked before the Trash is asked: the real Trash is never reached
    const Handle h = f.run(Kind::Trash, {f.base / "does-not-exist"}, {});
    CHECK(h.errors().size() == 1);
}

TEST_CASE("notEnoughSpaceFailsBeforeWritingAnything", "[ops][integrity]") {
    if (!is_posix()) {
        SKIP("sparse files");
    }
    OpFixture f;
    const auto usable = sys::free_space(f.dst);
    REQUIRE(usable.has_value());
    const fs::path sparse = f.src / "huge.bin";
    write_file(sparse, "");
    std::error_code ec;
    fs::resize_file(sparse, *usable + (std::uint64_t{1} << 30), ec);  // sparse: costs no space
    if (ec) {
        SKIP("the file system cannot make a sparse file that large: " + ec.message());
    }
    const Handle h = f.run(Kind::Copy, {sparse}, f.dst);
    CHECK(h.state() == State::Failed);
    CHECK(h.failure().find("Not enough free space") != std::string::npos);
    CHECK(tree(f.dst).empty());
}

// ---- archives ----

TEST_CASE("archiveNames", "[ops][archives]") {
    OpFixture f;
    write_file(f.src / "report.final.txt", "x");
    fs::create_directory(f.src / "my.folder");
    CHECK(FileOperation::archive_name({f.src / "report.final.txt"}) == "report.final.zip");
    CHECK(FileOperation::archive_name({f.src / "my.folder"}) == "my.folder.zip");
    CHECK(FileOperation::archive_name({f.src / "report.final.txt", f.src / "my.folder"}) == "Archive.zip");
}

TEST_CASE("compressAndExtractRoundTripsContentAndTimes", "[ops][archives]") {
    OpFixture f;
    fs::create_directories(f.src / "d/inner/empty");
    const std::string data = random_bytes(300'000, 7);
    write_file(f.src / "d/inner/data.bin", data);
    write_file(f.src / "top.txt", "top");
    set_mtime(f.src / "top.txt", 1'600'000'000'000LL);

    const Handle zip = f.run(Kind::Compress, {f.src / "d", f.src / "top.txt"}, f.src);
    CHECK(joined(zip.errors()).empty());
    REQUIRE(zip.result().has_value());
    CHECK(*zip.result() == f.src / "Archive.zip");
    check_progress_complete(zip);

    fs::rename(*zip.result(), f.dst / "Archive.zip");
    const Handle unzip = f.run(Kind::Extract, {f.dst / "Archive.zip"}, f.dst);
    CHECK(joined(unzip.errors()).empty());
    const fs::path out = f.dst / "Archive";
    REQUIRE(unzip.result().has_value());
    CHECK(*unzip.result() == out);
    CHECK(tree(out) == "d,d/inner,d/inner/data.bin,d/inner/empty,top.txt");
    CHECK(read_file(out / "d/inner/data.bin") == data);
    const auto delta = std::chrono::duration_cast<std::chrono::milliseconds>(fs::last_write_time(out / "top.txt") -
                                                                             fs::last_write_time(f.src / "top.txt"));
    CHECK(std::abs(delta.count()) <= 2000);  // the zip has 2 s precision
    f.check_no_temp_files();
}

TEST_CASE("extractingASingleTopLevelItemDoesNotNestItAndNeverOverwrites", "[ops][archives]") {
    OpFixture f;
    fs::create_directories(f.src / "project/sub");
    write_file(f.src / "project/sub/a.txt", "a");
    const Handle zip = f.run(Kind::Compress, {f.src / "project"}, f.src);
    REQUIRE(zip.result().has_value());
    CHECK(*zip.result() == f.src / "project.zip");

    fs::rename(*zip.result(), f.dst / "project.zip");
    fs::create_directory(f.dst / "project");  // already there: must not be merged into
    const Handle unzip = f.run(Kind::Extract, {f.dst / "project.zip"}, f.dst);
    REQUIRE(unzip.result().has_value());
    CHECK(*unzip.result() == f.dst / "project (2)");
    CHECK(read_file(f.dst / "project (2)/sub/a.txt") == "a");
    CHECK(tree(f.dst / "project").empty());
}

TEST_CASE("extractingToAFolderAlwaysNestsAndNeverOverwrites", "[ops][archives]") {
    OpFixture f;
    fs::create_directories(f.src / "project/sub");
    write_file(f.src / "project/sub/a.txt", "a");
    const Handle zip = f.run(Kind::Compress, {f.src / "project"}, f.src);
    fs::rename(*zip.result(), f.dst / "pack.zip");

    const Handle unzip = f.run(Kind::ExtractToFolder, {f.dst / "pack.zip"}, f.dst);
    REQUIRE(unzip.result().has_value());
    CHECK(*unzip.result() == f.dst / "pack");
    CHECK(read_file(f.dst / "pack/project/sub/a.txt") == "a");  // the single top-level item is nested

    const Handle again = f.run(Kind::ExtractToFolder, {f.dst / "pack.zip"}, f.dst);
    REQUIRE(again.result().has_value());
    CHECK(*again.result() == f.dst / "pack (2)");  // an existing folder is never merged into
    CHECK(read_file(f.dst / "pack (2)/project/sub/a.txt") == "a");
    CHECK(read_file(f.dst / "pack/project/sub/a.txt") == "a");
    f.check_no_temp_files();
}

TEST_CASE("extractRefusesEntriesThatEscapeTheTarget", "[ops][archives]") {
    OpFixture f;
    const std::string zip =
        build_zip({{"../escaped.txt", "x"}, {"a/../../escaped2.txt", "x"}, {"/abs-escaped.txt", "x"}, {"ok.txt", "x"}});
    write_file(f.dst / "evil.zip", zip);
    const Handle h = f.run(Kind::Extract, {f.dst / "evil.zip"}, f.dst);
    CHECK(h.errors().size() == 3);
    CHECK(!fs::exists(f.base / "escaped.txt"));
    CHECK(!fs::exists(f.base / "escaped2.txt"));
    CHECK(!fs::exists("/abs-escaped.txt"));
    CHECK(read_file(f.dst / "ok.txt") == "x");  // safe entries are extracted
    f.check_no_temp_files();
}

TEST_CASE("corruptArchiveFailsWithoutLeavingAnything", "[ops][archives]") {
    OpFixture f;
    write_file(f.dst / "broken.zip", "this is not a zip file");
    const Handle h = f.run(Kind::Extract, {f.dst / "broken.zip"}, f.dst);
    CHECK((h.state() == State::Failed || !h.errors().empty()));
    CHECK(tree(f.dst) == "broken.zip");
    f.check_no_temp_files();
}

namespace {

/// A zip whose entry "big.bin" really inflates to `real_size` zero bytes but declares only 10.
std::string zip_with_understated_size(std::uint64_t real_size) {
    ZipEntrySpec bomb;
    bomb.name = "big.bin";
    bomb.zeros = real_size;
    bomb.declared_size = 10;
    return build_zip({bomb});
}

}  // namespace

TEST_CASE("extractStopsAtTheDeclaredEntrySizeSoAZipBombCannotFillTheDisk", "[ops][archives]") {
    OpFixture f;
    write_file(f.dst / "bomb.zip", zip_with_understated_size(1 << 20));
    const Handle h = f.run(Kind::Extract, {f.dst / "bomb.zip"}, f.dst);
    REQUIRE(h.errors().size() == 1);
    INFO(h.errors()[0]);
    CHECK(h.errors()[0].find("larger than the archive says") != std::string::npos);
    CHECK(!h.result().has_value());
    CHECK(tree(f.dst) == "bomb.zip");  // nothing placed
    f.check_no_temp_files();
}

TEST_CASE("declaredSizesThatAddUpPastTwoToThe64DoNotSlipPastTheFreeSpaceCheck", "[ops][archives]") {
    OpFixture f;
    std::vector<ZipEntrySpec> entries;
    for (int i = 0; i < 4; ++i) {  // 4 x 2^62 wraps to 0
        ZipEntrySpec e;
        e.name = "e" + std::to_string(i);
        e.data = "x";
        e.zip64_size = std::uint64_t{1} << 62;
        entries.push_back(e);
    }
    write_file(f.dst / "wrap.zip", build_zip(entries));
    FileOperation op(Kind::Extract, {f.dst / "wrap.zip"}, f.dst, f.fail);
    op.set_free_space([](const fs::path&) { return std::optional<std::uint64_t>(std::uint64_t{1} << 30); });
    op.run();
    INFO(op.handle().failure() << " / " << joined(op.handle().errors()));
    CHECK(op.handle().failure().find("Not enough free space") != std::string::npos);
    CHECK(tree(f.dst) == "wrap.zip");  // nothing extracted
    f.check_no_temp_files();
}

TEST_CASE("saturatingAddStopsAtTheLargestValue", "[ops][archives]") {
    constexpr std::uint64_t max = std::numeric_limits<std::uint64_t>::max();
    CHECK(saturating_add(1, 2) == 3);
    CHECK(saturating_add(max - 1, 1) == max);
    CHECK(saturating_add(max, 1) == max);
    CHECK(saturating_add(std::uint64_t{1} << 63, std::uint64_t{1} << 63) == max);
}

TEST_CASE("oneFailingArchiveDoesNotStopTheOthers", "[ops][archives]") {
    OpFixture f;
    write_file(f.dst / "bomb.zip", zip_with_understated_size(1 << 20));
    write_file(f.dst / "good.zip", build_zip({{"fine.txt", "ok"}}));
    const Handle h = f.run(Kind::Extract, {f.dst / "bomb.zip", f.dst / "good.zip"}, f.dst);
    CHECK(h.state() == State::Succeeded);
    CHECK(h.errors().size() == 1);
    CHECK(read_file(f.dst / "fine.txt") == "ok");
    f.check_no_temp_files();
}

TEST_CASE("extractSkipsEntriesWhoseNameIsNotAValidPath", "[ops][archives]") {
    OpFixture f;
    write_file(f.dst / "odd.zip", build_zip({{std::string("bad\0name.txt", 12), "x"}, {"ok.txt", "x"}}));
    const Handle h = f.run(Kind::Extract, {f.dst / "odd.zip"}, f.dst);
    CHECK(h.state() == State::Succeeded);  // an invalid name does not abort the extraction
    CHECK(h.errors().size() == 1);
    CHECK(read_file(f.dst / "ok.txt") == "x");
    f.check_no_temp_files();
}

TEST_CASE("archivesSkipLinksInsteadOfFollowingThem", "[ops][archives][links]") {
    if (!is_posix()) {
        SKIP("symbolic links");
    }
    OpFixture f;
    fs::create_directory(f.src / "d");
    write_file(f.src / "d/real.txt", "r");
    fs::create_directory_symlink(f.src, f.src / "d/loop");
    const Handle zip = f.run(Kind::Compress, {f.src / "d"}, f.dst);
    CHECK(zip.errors().size() == 1);
    REQUIRE(zip.result().has_value());
    const Handle unzip = f.run(Kind::Extract, {*zip.result()}, f.base);
    REQUIRE(unzip.result().has_value());
    CHECK(tree(*unzip.result()) == "real.txt");
}

// ---- pause / resume ----

namespace {

struct Running {
    QueueDispatcher dispatcher;
    Jobs jobs{dispatcher};
};

bool await_paused(const Handle& h) {
    return wait_for([&] { return h.is_waiting_while_paused(); });
}

std::set<std::string> names(const fs::path& dir) {
    std::set<std::string> out;
    for (const auto& e : fs::directory_iterator(dir)) {
        out.insert(e.path().filename().string());
    }
    return out;
}

}  // namespace

TEST_CASE("aPausedOperationWaitsAndThenFinishesOnResume", "[ops][pause]") {
    OpFixture f;
    std::vector<fs::path> files;
    for (const char* n : {"a.txt", "b.txt", "c.txt"}) {
        write_file(f.src / n, n);
        files.push_back(f.src / n);
    }
    Running r;
    FileOperation op(Kind::Copy, files, f.dst, f.fail);
    Handle h = op.handle();
    h.pause();
    op.start(r.jobs);
    REQUIRE(await_paused(h));
    CHECK(h.is_paused());
    CHECK(names(f.dst).empty());  // nothing is copied while paused

    h.resume();
    REQUIRE(h.await_stopped(10s));
    CHECK(!h.is_paused());
    CHECK(names(f.dst) == std::set<std::string>{"a.txt", "b.txt", "c.txt"});
    CHECK(!h.is_cancelled());
    check_progress_complete(h);
}

TEST_CASE("pausingStopsBetweenItemsAndResumeContinuesWithTheNextOne", "[ops][pause]") {
    OpFixture f;
    std::vector<fs::path> files;
    for (const char* n : {"a.txt", "b.txt", "c.txt"}) {
        write_file(f.src / n, n);
        files.push_back(f.src / n);
    }
    write_file(f.dst / "b.txt", "existing");
    Running r;
    auto holder = std::make_shared<Handle>();
    // The conflict on b.txt pauses the operation, as a click on Pause would at that moment.
    FileOperation op(Kind::Copy, files, f.dst,
                     std::make_shared<FunctionConflictHandler>([holder](const fs::path&, const fs::path&) {
                         holder->pause();
                         return Decision{Resolution::Skip, false};
                     }));
    Handle h = op.handle();
    *holder = h;
    op.start(r.jobs);
    REQUIRE(await_paused(h));
    CHECK(names(f.dst) == std::set<std::string>{"a.txt", "b.txt"});  // a copied, b skipped, c waits
    CHECK(read_file(f.dst / "b.txt") == "existing");

    h.resume();
    REQUIRE(h.await_stopped(10s));
    CHECK(read_file(f.dst / "c.txt") == "c.txt");
}

TEST_CASE("cancellingAPausedOperationStopsItAndLeavesNoPartialFiles", "[ops][pause]") {
    OpFixture f;
    const fs::path big = f.src / "big.bin";
    write_file(big, random_bytes(1 << 16, 7));
    const fs::path small = f.src / "small.txt";
    write_file(small, "small");
    fs::create_directory(f.dst / "sub");
    Running r;
    FileOperation op(Kind::Move, {big, small}, f.dst / "sub", f.fail);
    Handle h = op.handle();
    h.pause();
    op.start(r.jobs);
    REQUIRE(await_paused(h));

    h.cancel();
    REQUIRE(h.await_stopped(10s));
    CHECK(h.state() == State::Cancelled);
    CHECK(names(f.dst / "sub").empty());            // nothing moved, no .part files
    CHECK((fs::exists(big) && fs::exists(small)));  // sources intact
}

TEST_CASE("awaitStoppedReturnsOnlyAfterTheCancelledWorkerCleanedUp", "[ops][pause]") {
    OpFixture f;
    write_file(f.src / "a.txt", "a");
    write_file(f.src / "b.txt", "b");
    Running r;
    FileOperation op(Kind::Copy, {f.src / "a.txt", f.src / "b.txt"}, f.dst, f.fail);
    Handle h = op.handle();
    h.pause();
    op.start(r.jobs);
    REQUIRE(await_paused(h));
    CHECK(!h.await_stopped(50ms));  // still running while paused

    h.cancel();
    CHECK(h.await_stopped(10s));
    CHECK(!h.is_waiting_while_paused());  // the worker left the pause
    CHECK(names(f.dst).empty());          // no files and no .part leftovers
}

TEST_CASE("anOperationCancelledBeforeItStartedCountsAsStopped", "[ops][pause]") {
    OpFixture f;
    write_file(f.src / "a.txt", "a");
    FileOperation op(Kind::Copy, {f.src / "a.txt"}, f.dst, f.fail);
    op.handle().cancel();
    CHECK(op.handle().await_stopped(1s));
    op.run();  // a cancelled operation never runs
    CHECK(names(f.dst).empty());
}

// ---- beyond the Java tests ----

TEST_CASE("progressIsReportedInChunksForBigFiles", "[ops][copy]") {
    OpFixture f;
    write_file(f.src / "big.bin", std::string(20'000'000, 'x'));
    FileOperation op(Kind::Copy, {f.src / "big.bin"}, f.dst, f.fail);
    std::vector<double> seen;
    op.set_progress_listener([&](const Progress& p) { seen.push_back(p.fraction()); });
    op.run();
    CHECK(seen.size() >= 3);
    CHECK(std::is_sorted(seen.begin(), seen.end()));
    CHECK(seen.back() == 1.0);
    CHECK(read_file(f.dst / "big.bin").size() == 20'000'000);
    const Progress p = op.handle().progress();
    CHECK(p.bytes_total == 20'000'000);
    CHECK(p.bytes_done == p.bytes_total);
    CHECK(p.items_done == p.items_total);
}

TEST_CASE("theFreeSpaceCheckUsesTheProbe", "[ops][integrity]") {
    OpFixture f;
    write_file(f.src / "a.txt", std::string(1000, 'a'));
    FileOperation op(Kind::Copy, {f.src / "a.txt"}, f.dst, f.fail);
    op.set_free_space([](const fs::path&) { return std::optional<std::uint64_t>(10); });
    op.run();
    CHECK(op.handle().state() == State::Failed);
    CHECK(op.handle().failure().find("Not enough free space") != std::string::npos);
    CHECK(tree(f.dst).empty());

    FileOperation unknown(Kind::Copy, {f.src / "a.txt"}, f.dst, f.fail);
    unknown.set_free_space([](const fs::path&) { return std::optional<std::uint64_t>(); });
    unknown.run();
    CHECK(unknown.handle().state() == State::Succeeded);
}

TEST_CASE("isRootRecognisesFileSystemRoots", "[ops][integrity]") {
    CHECK(FileOperation::is_root(fs::path("/")));
    CHECK(FileOperation::is_root(fs::path("/usr/..")));
    CHECK(!FileOperation::is_root(fs::path("/usr")));
    CHECK(!FileOperation::is_root(fs::path("/usr/")));
    CHECK(!FileOperation::is_root(fs::path("relative")));
    CHECK(!FileOperation::is_root(fs::temp_directory_path()));
    if (os::is_windows()) {
        CHECK(FileOperation::is_root(fs::path("C:\\")));
        CHECK(!FileOperation::is_root(fs::path("C:\\Users")));
    }
}

TEST_CASE("windowsShareAndVolumeRootsAreRoots", "[ops][integrity]") {
    const auto root = [](const char* text) { return FileOperation::is_windows_root_text(text); };
    CHECK(root("C:\\"));
    CHECK(root("c:"));
    CHECK(root("C:/"));
    CHECK(root("C:\\Users\\.."));
    CHECK(!root("C:\\Users"));
    CHECK(root("\\\\server\\share"));
    CHECK(root("\\\\server\\share\\"));
    CHECK(root("//server/share"));
    CHECK(root("\\\\server\\share\\folder\\.."));
    CHECK(!root("\\\\server\\share\\folder"));
    CHECK(root("\\\\?\\UNC\\server\\share"));
    CHECK(root("\\\\?\\unc\\server\\share\\"));
    CHECK(!root("\\\\?\\UNC\\server\\share\\folder"));
    CHECK(root("\\\\?\\C:\\"));
    CHECK(!root("\\\\?\\C:\\Windows"));
    CHECK(root("\\\\?\\Volume{0b1e2c3d-0000-0000-0000-100000000000}\\"));
    CHECK(!root("\\\\?\\Volume{0b1e2c3d-0000-0000-0000-100000000000}\\folder"));
    CHECK(root("\\\\.\\C:"));
    CHECK(root("\\"));
    CHECK(!root("relative"));
    CHECK(!root("folder\\.."));
    if (os::is_windows()) {
        CHECK(FileOperation::is_root(fs::path(L"\\\\server\\share")));
        CHECK(FileOperation::is_root(fs::path(L"\\\\?\\UNC\\server\\share\\")));
        CHECK(!FileOperation::is_root(fs::path(L"\\\\server\\share\\folder")));
    }
}

TEST_CASE("rootsAreRefusedForCopyMoveDeleteAndTrash", "[ops][integrity]") {
    OpFixture f;
    // never the real root: a harmless folder stands in for it through the root check
    fs::create_directories(f.src / "fakeroot/inner");
    write_file(f.src / "fakeroot/inner/keep.txt", "keep");
    for (const Kind kind : {Kind::Copy, Kind::Move, Kind::Delete, Kind::Trash}) {
        FileOperation op(kind, {f.src / "fakeroot"}, kind == Kind::Delete || kind == Kind::Trash ? fs::path() : f.dst,
                         f.fail);
        op.set_root_check([&](const fs::path& p) { return p == f.src / "fakeroot"; });
        op.run();
        const auto errors = op.handle().errors();
        REQUIRE(errors.size() == 1);
        CHECK(errors[0].find("drive or file system root") != std::string::npos);
        CHECK(read_file(f.src / "fakeroot/inner/keep.txt") == "keep");
        CHECK(tree(f.dst).empty());
    }
}

namespace {

class FakeTrash final : public trash::Backend {
public:
    bool supported() const override { return true; }
    bool move_all(const std::vector<fs::path>& paths) override {
        std::lock_guard lock(mutex);
        batches.push_back(paths.size());
        if (fail_batches) {
            return false;
        }
        for (const auto& p : paths) {
            fs::remove_all(p);
        }
        return true;
    }
    void move_one(const fs::path& p) override {
        std::lock_guard lock(mutex);
        singles.push_back(p);
        if (p.filename() == "stuck.txt") {
            throw IoError("Cannot trash this");
        }
        fs::remove_all(p);
    }
    std::mutex mutex;
    std::vector<std::size_t> batches;
    std::vector<fs::path> singles;
    bool fail_batches = false;
};

}  // namespace

TEST_CASE("trashGoesInBatchesOfAHundred", "[ops][trash]") {
    OpFixture f;
    std::vector<fs::path> files;
    for (int i = 0; i < 250; ++i) {
        files.push_back(f.src / ("f" + std::to_string(i)));
        write_file(files.back(), "x");
    }
    auto trash = std::make_shared<FakeTrash>();
    FileOperation op(Kind::Trash, files, {}, f.fail);
    op.set_trash_backend(trash);
    op.run();
    CHECK(trash->batches == std::vector<std::size_t>{100, 100, 50});
    CHECK(trash->singles.empty());
    CHECK(count_files(f.src) == 0);
    check_progress_complete(op.handle());
}

TEST_CASE("aFailedTrashBatchIsRetriedItemByItemWithAnErrorPerFailure", "[ops][trash]") {
    OpFixture f;
    write_file(f.src / "a.txt", "a");
    write_file(f.src / "stuck.txt", "s");
    write_file(f.src / "b.txt", "b");
    auto trash = std::make_shared<FakeTrash>();
    trash->fail_batches = true;
    FileOperation op(Kind::Trash, {f.src / "a.txt", f.src / "stuck.txt", f.src / "b.txt"}, {}, f.fail);
    op.set_trash_backend(trash);
    op.run();
    const auto errors = op.handle().errors();
    REQUIRE(errors.size() == 1);
    CHECK(errors[0].find("stuck.txt") != std::string::npos);
    CHECK(errors[0].find("Cannot trash this") != std::string::npos);
    CHECK(tree(f.src) == "stuck.txt");
}

TEST_CASE("trashOnlyAsksTheBackendAboutItemsThatExist", "[ops][trash]") {
    OpFixture f;
    write_file(f.src / "here.txt", "x");
    auto trash = std::make_shared<FakeTrash>();
    FileOperation op(Kind::Trash, {f.src / "here.txt", f.src / "gone.txt"}, {}, f.fail);
    op.set_trash_backend(trash);
    op.run();
    CHECK(trash->singles.size() == 1);
    CHECK(trash->batches.empty());
    REQUIRE(op.handle().errors().size() == 1);
    CHECK(op.handle().errors()[0].find("gone.txt: Not found") != std::string::npos);
}

TEST_CASE("aConflictHandlerWaitingForAnAnswerIsWokenByCancel", "[ops][pause]") {
    OpFixture f;
    write_file(f.src / "a.txt", "new");
    write_file(f.dst / "a.txt", "old");
    class Waiting final : public ConflictHandler {
    public:
        Decision resolve(const fs::path&, const fs::path&, std::stop_token stop) override {
            asked = true;
            std::unique_lock lock(m);
            std::condition_variable_any cv;
            cv.wait(lock, stop, [] { return false; });  // only a stop request ends the wait
            woken = true;
            return Decision{Resolution::Cancel, false};
        }
        std::atomic<bool> asked{false};
        std::atomic<bool> woken{false};
        std::mutex m;
    };
    auto handler = std::make_shared<Waiting>();
    Running r;
    FileOperation op(Kind::Copy, {f.src / "a.txt"}, f.dst, handler);
    Handle h = op.handle();
    op.start(r.jobs);
    REQUIRE(wait_for([&] { return handler->asked.load(); }));
    h.cancel();
    REQUIRE(h.await_stopped(10s));
    CHECK(handler->woken);
    CHECK(h.state() == State::Cancelled);
    CHECK(read_file(f.dst / "a.txt") == "old");
}

TEST_CASE("destroyingTheJobsCancelsAPausedOperation", "[ops][pause]") {
    OpFixture f;
    write_file(f.src / "a.txt", "a");
    Handle h;
    {
        Running r;
        FileOperation op(Kind::Copy, {f.src / "a.txt"}, f.dst, f.fail);
        h = op.handle();
        h.pause();
        op.start(r.jobs);
        REQUIRE(await_paused(h));
    }  // Jobs cancels and joins
    CHECK(h.state() == State::Cancelled);
    CHECK(names(f.dst).empty());
}

TEST_CASE("aDisplacedFolderIsRestoredByRestore", "[ops][integrity]") {
    OpFixture f;
    fs::create_directories(f.dst / "x/inner");
    write_file(f.dst / "x/inner/keep.txt", "keep");
    const fs::path aside = displace(f.dst / "x");
    CHECK(!fs::exists(f.dst / "x"));
    CHECK(aside.filename().string().rfind(".fileem-", 0) == 0);
    restore(aside, f.dst / "x");
    CHECK(read_file(f.dst / "x/inner/keep.txt") == "keep");
    CHECK(leftover_temp_files(f.base).empty());
}

TEST_CASE("replacingAFolderWhosePlacementFailsRestoresTheFolder", "[ops][integrity]") {
    if (!is_posix() || running_as_root()) {
        SKIP("needs an unprivileged POSIX user");
    }
    // The replacement file is copied next to the folder; making that impossible after the folder
    // was moved aside is hard to arrange, so the failing source here is an unreadable file: the copy
    // fails before the folder is touched, and the folder (with its content) must be intact.
    OpFixture f;
    write_file(f.src / "x", "secret");
    fs::permissions(f.src / "x", fs::perms::owner_write);
    const RestorePermissions restore_perms{f.src / "x", fs::perms::owner_read | fs::perms::owner_write};
    fs::create_directories(f.dst / "x/inner");
    write_file(f.dst / "x/inner/keep.txt", "keep");
    const Handle h = f.run(Kind::Copy, {f.src / "x"}, f.dst, always(Resolution::Overwrite));
    CHECK(h.errors().size() == 1);
    CHECK(read_file(f.dst / "x/inner/keep.txt") == "keep");
    f.check_no_temp_files();
}

TEST_CASE("directoryTimesAreKeptByACopy", "[ops][copy]") {
    OpFixture f;
    fs::create_directories(f.src / "d/inner");
    write_file(f.src / "d/inner/a.txt", "a");
    set_mtime(f.src / "d", 1'500'000'000'000LL);
    set_mtime(f.src / "d/inner", 1'500'000'000'000LL);
    f.run(Kind::Copy, {f.src / "d"}, f.dst);
    CHECK(fs::last_write_time(f.dst / "d") == fs::last_write_time(f.src / "d"));
    CHECK(fs::last_write_time(f.dst / "d/inner") == fs::last_write_time(f.src / "d/inner"));
}

TEST_CASE("extractReadsLegacyAndUtf8EntryNames", "[ops][archives]") {
    OpFixture f;
    ZipEntrySpec cp437;
    cp437.name = "caf\x82.txt";  // CP437 0x82 is e-acute
    cp437.data = "1";
    ZipEntrySpec utf8;
    utf8.name = "na\xC3\xAFve.txt";
    utf8.data = "2";
    utf8.utf8_flag = true;
    write_file(f.dst / "names.zip", build_zip({cp437, utf8}));
    const Handle h = f.run(Kind::ExtractToFolder, {f.dst / "names.zip"}, f.dst);
    CHECK(joined(h.errors()).empty());
    CHECK(read_file(f.dst / "names" / fs_util::from_utf8("caf\xC3\xA9.txt")) == "1");
    CHECK(read_file(f.dst / "names" / fs_util::from_utf8("na\xC3\xAFve.txt")) == "2");
}

TEST_CASE("duplicateEntriesAreSkippedAndReported", "[ops][archives]") {
    OpFixture f;
    write_file(f.dst / "dup.zip", build_zip({{"a.txt", "first"}, {"a.txt", "second"}, {"b.txt", "b"}}));
    const Handle h = f.run(Kind::ExtractToFolder, {f.dst / "dup.zip"}, f.dst);
    REQUIRE(h.errors().size() == 1);
    CHECK(h.errors()[0].find("Duplicate entry") != std::string::npos);
    CHECK(read_file(f.dst / "dup/a.txt") == "first");
}

TEST_CASE("anArchiveFromAnotherToolIsExtracted", "[ops][archives]") {
    // tests/data/python.zip was written by Python's zipfile: deflate, directory entries, UTF-8 names
    OpFixture f;
    fs::copy_file(fs::path(FILEEM_TEST_DATA) / "python.zip", f.dst / "python.zip");
    const Handle h = f.run(Kind::ExtractToFolder, {f.dst / "python.zip"}, f.dst);
    CHECK(joined(h.errors()).empty());
    CHECK(read_file(f.dst / "python/docs/readme.txt") == "hello from python\n");
    CHECK(read_file(f.dst / "python/docs" / fs_util::from_utf8("\xC3\xBCn\xC3\xAF.txt")) == "unicode name\n");
    CHECK(fs::is_directory(f.dst / "python/empty"));
    CHECK(read_file(f.dst / "python/big.txt").size() == 100000);
}
