// Tests of listing (the Rust crate's listing.rs tests; Java's FileTable comparator).
#include "core/listing.h"

#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <filesystem>
#include <string>
#include <vector>

#include "temp_dir.h"

using namespace fileem;
using fileem::testing::TempDir;
using fileem::testing::write_file;
namespace fs = std::filesystem;

namespace {

std::vector<std::string> names(const std::vector<FileEntry>& entries) {
    std::vector<std::string> out;
    for (const auto& e : entries) {
        out.push_back(e.name());
    }
    return out;
}

void sort_by(std::vector<FileEntry>& entries, listing::SortKey key, bool ascending) {
    std::sort(entries.begin(), entries.end(),
              [&](const FileEntry& a, const FileEntry& b) { return listing::less(a, b, key, ascending); });
}

using Names = std::vector<std::string>;

}  // namespace

TEST_CASE("sort keys round trip their session ids", "[listing]") {
    for (const auto k : listing::kSortKeys) {
        CHECK(listing::from_id(listing::id(k)) == k);
    }
    CHECK_FALSE(listing::from_id("attributes").has_value());  // not a sort column
}

TEST_CASE("lists everything and sorts folders first naturally", "[listing]") {
    TempDir dir;
    for (const char* f : {"b10.txt", "b2.txt", ".hidden", "A.txt"}) {
        write_file(dir / f, "x");
    }
    fs::create_directory(dir / "zeta");
    fs::create_directory(dir / "alpha");
    auto result = listing::list(dir.path());
    REQUIRE_FALSE(result.error);
    sort_by(result.entries, listing::SortKey::Name, true);
    CHECK(names(result.entries) == Names{"alpha", "zeta", ".hidden", "A.txt", "b2.txt", "b10.txt"});
    sort_by(result.entries, listing::SortKey::Name, false);
    CHECK(names(result.entries) ==
          Names{"zeta", "alpha", "b10.txt", "b2.txt", "A.txt", ".hidden"});  // folders stay first
}

TEST_CASE("sorting by extension keeps folders first", "[listing]") {
    TempDir dir;
    fs::create_directory(dir / "z.dir");
    for (const char* f : {"b.txt", "a.zip", "c.md"}) {
        write_file(dir / f);
    }
    auto result = listing::list(dir.path());
    sort_by(result.entries, listing::SortKey::Extension, true);
    CHECK(names(result.entries) == Names{"z.dir", "c.md", "b.txt", "a.zip"});
}

TEST_CASE("size sort breaks ties by name", "[listing]") {
    TempDir dir;
    write_file(dir / "big", "xxxx");
    write_file(dir / "b", "x");
    write_file(dir / "a", "x");
    auto result = listing::list(dir.path());
    sort_by(result.entries, listing::SortKey::Size, true);
    CHECK(names(result.entries) == Names{"a", "b", "big"});
    sort_by(result.entries, listing::SortKey::Size, false);
    CHECK(names(result.entries) == Names{"big", "b", "a"});
}

TEST_CASE("a cancelled listing stops", "[listing]") {
    TempDir dir;
    write_file(dir / "a", "x");
    std::stop_source source;
    source.request_stop();
    const auto result = listing::list(dir.path(), source.get_token());
    CHECK(result.cancelled);
    CHECK(result.entries.empty());
}

TEST_CASE("a folder that cannot be read reports an error", "[listing]") {
    TempDir dir;
    const auto result = listing::list(dir / "missing");
    CHECK(result.error);
    CHECK(result.entries.empty());
}

TEST_CASE("subfolders are sorted and hidden ones optional", "[listing]") {
    TempDir dir;
    for (const char* f : {"x10", "x9", ".git"}) {
        fs::create_directory(dir / f);
    }
    testing::make_hidden(dir / ".git");
    write_file(dir / "file", "x");
    CHECK(names(listing::subfolders(dir.path(), false).entries) == Names{"x9", "x10"});
    CHECK(names(listing::subfolders(dir.path(), true).entries) == Names{".git", "x9", "x10"});
}

TEST_CASE("subfolders include links to folders", "[listing]") {
    TempDir dir;
    fs::create_directory(dir / "real");
    write_file(dir / "file", "x");
    if (!testing::make_symlink(dir / "real", dir / "alias") || !testing::make_symlink(dir / "file", dir / "flink")) {
        SKIP("the OS refuses symbolic links");
    }
    CHECK(names(listing::subfolders(dir.path(), false).entries) == Names{"alias", "real"});
}
