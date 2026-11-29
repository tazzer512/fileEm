// The Trash code that can be tested without the real Trash: the freedesktop fallback into a temp
// data home, the path encoding, and the real backend only for items that do not exist.
#include "ops/trash.h"

#include <catch2/catch_test_macros.hpp>
#include <filesystem>

#include "core/os.h"
#include "ops_support.h"

using namespace fileem;
using namespace fileem::testing;
using namespace fileem::ops;
namespace fs = std::filesystem;

TEST_CASE("trashInfoPathsArePercentEncoded", "[ops][trash]") {
    CHECK(trash::encode_trash_path("/home/me/a b/c%d.txt") == "/home/me/a%20b/c%25d.txt");
    CHECK(trash::encode_trash_path(fs_util::from_utf8("/home/me/caf\xC3\xA9")) == "/home/me/caf%C3%A9");
    CHECK(trash::encode_trash_path("/tmp/dir/") == "/tmp/dir");
    CHECK(trash::encode_trash_path("/") == "/");
}

TEST_CASE("theFreedesktopFallbackWritesInfoAndMovesTheItem", "[ops][trash]") {
    if (!os::is_posix()) {
        SKIP("freedesktop trash");
    }
    TempDir d;
    const fs::path data_home = d / "share";  // a temp "data home": never the real Trash
    fs::create_directory(data_home);
    write_file(d / "a.txt", "A");
    trash::freedesktop_trash(d / "a.txt", data_home);
    CHECK(!fs::exists(d / "a.txt"));
    CHECK(read_file(data_home / "Trash/files/a.txt") == "A");
    const std::string info = read_file(data_home / "Trash/info/a.txt.trashinfo");
    CHECK(info.find("[Trash Info]\nPath=" + trash::encode_trash_path(d / "a.txt") + "\n") == 0);
    CHECK(info.find("DeletionDate=") != std::string::npos);

    write_file(d / "a.txt", "second");  // the same name again gets a numbered trash name
    trash::freedesktop_trash(d / "a.txt", data_home);
    CHECK(read_file(data_home / "Trash/files/a.txt.2") == "second");
    CHECK(fs::exists(data_home / "Trash/info/a.txt.2.trashinfo"));
}

TEST_CASE("theRealBackendIsOnlyAskedAboutNothingInTests", "[ops][trash]") {
    // The system backend must never touch the real Trash from a test: an operation on a path that
    // does not exist reports "Not found" before the backend is called.
    TempDir d;
    FileOperation op(Kind::Trash, {d / "missing"}, {}, nullptr);
    op.run();
    REQUIRE(op.handle().errors().size() == 1);
    CHECK(op.handle().errors()[0].find("Not found") != std::string::npos);
    CHECK(trash::system_backend()->supported());
}
