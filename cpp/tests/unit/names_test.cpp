// Port of the Rust names.rs tests: rename never replaces, case-only renames, new items.
#include "ops/names.h"

#include <catch2/catch_test_macros.hpp>
#include <filesystem>

#include "ops/io_error.h"
#include "ops_support.h"

using namespace fileem;
using namespace fileem::testing;
using namespace fileem::ops;
namespace fs = std::filesystem;

TEST_CASE("renamesAndNeverReplaces", "[ops][names]") {
    TempDir d;
    write_file(d / "a.txt", "A");
    write_file(d / "b.txt", "B");
    const fs::path renamed = names::rename(d / "a.txt", " c.txt ");
    CHECK(renamed == d / "c.txt");  // names are trimmed
    CHECK(read_file(renamed) == "A");

    try {
        names::rename(renamed, "b.txt");
        FAIL("replacing must fail");
    } catch (const IoError& e) {
        CHECK(e.is(std::errc::file_exists));
    }
    CHECK(read_file(d / "b.txt") == "B");  // the existing file is intact
    CHECK(read_file(renamed) == "A");      // and so is the one being renamed

    CHECK_THROWS_AS(names::rename(renamed, "bad/name"), IoError);
    CHECK(names::rename(renamed, "c.txt") == renamed);  // the same name is a no-op
}

TEST_CASE("caseOnlyRenamesWork", "[ops][names]") {
    TempDir d;
    write_file(d / "readme.md", "x");
    const fs::path r = names::rename(d / "readme.md", "README.md");
    CHECK(tree(d.path()) == "README.md");
    CHECK(read_file(r) == "x");
}

TEST_CASE("renamingADirectoryKeepsItsContent", "[ops][names]") {
    TempDir d;
    fs::create_directories(d / "old/inner");
    write_file(d / "old/inner/f", "x");
    names::rename(d / "old", "new");
    CHECK(tree(d.path()) == "new,new/inner,new/inner/f");
}

TEST_CASE("nameProblems", "[ops][names]") {
    TempDir d;
    write_file(d / "taken.txt", "");
    CHECK(!names::name_problem(d.path(), "free.txt"));
    const auto taken = names::name_problem(d.path(), "taken.txt");
    REQUIRE(taken);
    CHECK(taken->find("already exists") != std::string::npos);
    CHECK(!names::name_problem(d.path(), "taken.txt", d / "taken.txt"));  // renaming to itself
    CHECK(names::name_problem(d.path(), ""));
    CHECK(names::name_problem(d.path(), "a/b"));
}

TEST_CASE("creatingNeverReplaces", "[ops][names]") {
    TempDir d;
    const fs::path folder = names::create_folder(d.path(), "New folder");
    CHECK(fs::is_directory(folder));
    CHECK_THROWS_AS(names::create_folder(d.path(), "New folder"), IoError);
    write_file(d / "f.txt", "keep");
    CHECK_THROWS_AS(names::create_file(d.path(), "f.txt"), IoError);
    CHECK(read_file(d / "f.txt") == "keep");
    CHECK(fs::is_regular_file(names::create_file(d.path(), "g.txt")));
}

TEST_CASE("suggestedNamesAreFree", "[ops][names]") {
    TempDir d;
    CHECK(names::suggest_name(d.path(), "New folder") == "New folder");
    fs::create_directory(d / "New folder");
    CHECK(names::suggest_name(d.path(), "New folder") == "New folder (2)");
    write_file(d / "New Text Document.txt", "");
    CHECK(names::suggest_name(d.path(), "New Text Document.txt") == "New Text Document (2).txt");
}
