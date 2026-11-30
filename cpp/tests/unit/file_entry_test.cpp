// Port of FileEntryTest.
#include "core/file_entry.h"

#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <filesystem>
#include <limits>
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

// CORE-2: times outside 1677-2262 overflowed the nanosecond FileTime (UB; a zero FILETIME showed a
// year around 2192). They are clamped now, and a zero FILETIME is no time at all.
TEST_CASE("file times outside what nanoseconds hold are clamped, a zero FILETIME is no time", "[file_entry]") {
    using std::chrono::nanoseconds;
    const FileTime latest{nanoseconds(std::numeric_limits<std::int64_t>::max())};
    const FileTime earliest{nanoseconds(std::numeric_limits<std::int64_t>::min())};

    // compared as counts: Catch2 cannot print a nanosecond system_clock time_point on MSVC
    const auto ns = [](FileTime t) { return t.time_since_epoch().count(); };
    CHECK(ns(file_time::from_unix(1'000'000'000, 5)) == ns(FileTime(nanoseconds(1'000'000'000'000'000'005))));
    CHECK(ns(file_time::from_unix(-1, 0)) == ns(FileTime(nanoseconds(-1'000'000'000))));
    CHECK(ns(file_time::from_unix(std::numeric_limits<std::int64_t>::max(), 999'999'999)) == ns(latest));
    CHECK(ns(file_time::from_unix(std::numeric_limits<std::int64_t>::min(), 0)) == ns(earliest));
    CHECK(ns(file_time::from_unix(10'000'000'000, 0)) == ns(latest));    // year 2286
    CHECK(ns(file_time::from_unix(-10'000'000'000, 0)) == ns(earliest));  // year 1653

    CHECK_FALSE(file_time::from_windows_ticks(0));
    CHECK(ns(file_time::from_windows_ticks(116444736000000000ULL).value()) == ns(FileTime(nanoseconds(0))));  // 1970
    CHECK(ns(file_time::from_windows_ticks(116444736000000001ULL).value()) == ns(FileTime(nanoseconds(100))));
    CHECK(ns(file_time::from_windows_ticks(1).value()) == ns(earliest));                                  // 1601
    CHECK(ns(file_time::from_windows_ticks(std::numeric_limits<std::uint64_t>::max()).value()) == ns(latest));
    CHECK(ns(file_time::from_windows_ticks(0x7fffffffffffffffULL).value()) == ns(latest));  // year 30828
}
