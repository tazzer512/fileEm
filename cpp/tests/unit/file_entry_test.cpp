// Port of FileEntryTest.
#include "core/file_entry.h"

#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <filesystem>
#include <regex>

#include "core/os.h"
#include "temp_dir.h"

using namespace fileem;
using fileem::testing::TempDir;
using fileem::testing::write_file;
namespace fs = std::filesystem;

TEST_CASE("readsRegularFile", "[file_entry]") {
    TempDir dir;
    const fs::path f = dir / "Report.PDF";
    write_file(f, "12345");
    const FileTime when{std::chrono::milliseconds(1'000'000'000'000)};
    fs::last_write_time(f, std::chrono::time_point_cast<fs::file_time_type::duration>(std::chrono::clock_cast<fs::file_time_type::clock>(
                                  std::chrono::time_point_cast<std::chrono::milliseconds>(when))));
    // clock_cast: MSVC's file clock has no from_sys; milliseconds: nanoseconds overflow on the way to its epoch, 1601
    const FileEntry e = FileEntry::read(f);
    CHECK(e.name() == "Report.PDF");
    CHECK(e.size() == 5);
    CHECK_FALSE(e.is_directory());
    CHECK_FALSE(e.is_symlink());
    CHECK(e.extension() == "pdf");
    CHECK(e.category() == file_types::Category::Pdf);
    REQUIRE(e.modified().has_value());
    CHECK(std::chrono::duration_cast<std::chrono::milliseconds>(e.modified()->time_since_epoch()).count() ==
          1'000'000'000'000);
}

TEST_CASE("foldersHaveNoSize", "[file_entry]") {
    TempDir dir;
    fs::create_directory(dir / "sub.d");
    const FileEntry e = FileEntry::read(dir / "sub.d");
    CHECK(e.is_directory());
    CHECK(e.size() == -1);
    CHECK(e.type() == "Folder");
    CHECK(e.extension() == "");
}

TEST_CASE("missingPathStillProducesARow", "[file_entry]") {
    TempDir dir;
    const FileEntry e = FileEntry::read(dir / "gone");
    CHECK(e.name() == "gone");
    CHECK_FALSE(e.modified().has_value());
    CHECK(e.attributes() == "");
}

TEST_CASE("posixDotFilesAreHiddenAndAttributesShowPermissions", "[file_entry]") {
    if (!os::is_posix()) {
        SKIP("POSIX attributes only");
    }
    TempDir dir;
    write_file(dir / ".secret", "x");
    const FileEntry e = FileEntry::read(dir / ".secret");
    CHECK(e.is_hidden());
    CHECK(std::regex_match(e.attributes(), std::regex("-[rwx-]{9}  .*")));
    CHECK(FileEntry::read(dir.path()).attributes().starts_with('d'));
}

TEST_CASE("symlinksReportTheTargetAndBrokenLinksDoNotFail", "[file_entry]") {
    if (!os::is_posix()) {
        SKIP("POSIX links only");
    }
    TempDir dir;
    write_file(dir / "t.txt", "abc");
    if (!testing::make_symlink(dir / "t.txt", dir / "link")) {
        SKIP("the OS refuses symbolic links");
    }
    const FileEntry e = FileEntry::read(dir / "link");
    CHECK(e.is_symlink());
    CHECK(e.size() == 3);
    CHECK(e.attributes().starts_with('l'));

    REQUIRE(testing::make_symlink(dir.path() / "..", dir / "dlink"));
    CHECK(FileEntry::read(dir / "dlink").is_directory());
    CHECK(FileEntry::read(dir / "dlink").type() == "Folder link");

    REQUIRE(testing::make_symlink(dir / "nothing", dir / "broken"));
    const FileEntry b = FileEntry::read(dir / "broken");
    CHECK(b.is_symlink());
    CHECK_FALSE(b.is_directory());
}

TEST_CASE("the owner is looked up only when asked for", "[file_entry]") {
    TempDir dir;
    write_file(dir / "a", "x");
    const auto before = FileEntry::owner_lookups();
    const FileEntry e = FileEntry::read(dir / "a");
    CHECK(FileEntry::owner_lookups() == before);
    const std::string attributes = e.attributes();
    if (os::is_posix()) {
        CHECK(FileEntry::owner_lookups() == before + 1);
        CHECK(e.attributes() == attributes);  // built once
        CHECK_FALSE(e.owner().empty());
    }
}

TEST_CASE("file names with raw bytes survive", "[file_entry]") {
    if (!os::is_posix()) {
        SKIP("Linux names are bytes");
    }
    TempDir dir;
    const std::string raw =
        "bad\xFF"
        "name.txt";
    write_file(dir.path() / raw, "x");
    const FileEntry e = FileEntry::read(dir.path() / raw);
    CHECK(e.name() == raw);
    CHECK(e.size() == 1);
    CHECK(e.extension() == "txt");
}
