// Port of FsUtilTest. The Windows-only Java tests run here through validate_name's explicit
// `windows_rules` argument, so the Windows rules are tested on every OS.
#include "core/fs_util.h"

#include <catch2/catch_test_macros.hpp>
#include <filesystem>
#include <string>

#include "core/os.h"
#include "temp_dir.h"

using namespace fileem;
using fileem::testing::TempDir;
using fileem::testing::write_file;
namespace fs = std::filesystem;

TEST_CASE("uniqueNameReturnsWantedNameWhenFree", "[fs_util]") {
    TempDir dir;
    CHECK(fs_util::unique_name(dir / "a.txt", false) == dir / "a.txt");
}

TEST_CASE("uniqueNameNumbersBeforeTheExtension", "[fs_util]") {
    TempDir dir;
    write_file(dir / "a.txt");
    write_file(dir / "a (2).txt");
    CHECK(fs_util::unique_name(dir / "a.txt", false) == dir / "a (3).txt");
}

TEST_CASE("uniqueNameCopySuffix", "[fs_util]") {
    TempDir dir;
    write_file(dir / "a.txt");
    CHECK(fs_util::unique_name(dir / "a.txt", true) == dir / "a - Copy.txt");
    write_file(dir / "a - Copy.txt");
    CHECK(fs_util::unique_name(dir / "a.txt", true) == dir / "a - Copy (2).txt");
}

TEST_CASE("uniqueNameKeepsDotsInFolderNames", "[fs_util]") {
    TempDir dir;
    fs::create_directory(dir / "v1.2");
    CHECK(fs_util::unique_name(dir / "v1.2", false) == dir / "v1.2 (2)");
}

TEST_CASE("uniqueNameDotFilesAreNotSplitAtTheLeadingDot", "[fs_util]") {
    TempDir dir;
    write_file(dir / ".bashrc");
    CHECK(fs_util::unique_name(dir / ".bashrc", false) == dir / ".bashrc (2)");
}

TEST_CASE("validateNameRejectsEmptyDotsAndSlashes", "[fs_util]") {
    CHECK(fs_util::validate_name(""));
    CHECK(fs_util::validate_name("   "));
    CHECK(fs_util::validate_name("."));
    CHECK(fs_util::validate_name(".."));
    CHECK(fs_util::validate_name("a/b"));
    CHECK(fs_util::validate_name(std::string("a\0b", 3)));
    CHECK_FALSE(fs_util::validate_name("normal name.txt"));
    CHECK_FALSE(fs_util::validate_name(".hidden"));
    // the Linux rules accept what only Windows refuses
    if (!os::is_windows()) {
        CHECK_FALSE(fs_util::validate_name("a:b"));
        CHECK_FALSE(fs_util::validate_name("trailing."));
    }
}

TEST_CASE("validateNameRejectsWindowsReservedCharactersOnWindows", "[fs_util]") {
    CHECK(fs_util::validate_name("a:b", true));
    CHECK(fs_util::validate_name("a?", true));
    CHECK(fs_util::validate_name("trailing.", true));
    CHECK(fs_util::validate_name("trailing ", true));
    CHECK(fs_util::validate_name("a|b", true));
    CHECK(fs_util::validate_name("a\\b", true));
    CHECK_FALSE(fs_util::validate_name("fine.txt", true));
    if (os::is_windows()) {
        CHECK(fs_util::validate_name("a:b"));
    }
}

TEST_CASE("validateNameRejectsWindowsDeviceNamesOnWindows", "[fs_util]") {
    for (const char* reserved : {"CON", "nul", "Aux.txt", "COM1", "lpt9.log", "PRN.tar.gz", "COM\xC2\xB9"}) {
        INFO(reserved);
        CHECK(fs_util::validate_name(reserved, true));
    }
    CHECK(fs_util::validate_name("tab\there", true));
    CHECK_FALSE(fs_util::validate_name("CONSOLE.txt", true));
    CHECK_FALSE(fs_util::validate_name("com10", true));
    CHECK_FALSE(fs_util::validate_name("null", true));
    CHECK_FALSE(fs_util::validate_name("nul.txt", false));  // Linux has no device names
}

TEST_CASE("nameMatcherPlainTextIsCaseInsensitiveContains", "[fs_util]") {
    const auto m = fs_util::name_matcher("Rep");
    CHECK(m("report.pdf"));
    CHECK(m("MY_REPORT"));
    CHECK_FALSE(m("other"));
    CHECK(fs_util::name_matcher("")("anything"));
    CHECK(fs_util::name_matcher("  ")("anything"));
    // non-ASCII letters fold too
    CHECK(fs_util::name_matcher("\xC3\xA9t\xC3\xA9")("\xC3\x89T\xC3\x89.txt"));
}

TEST_CASE("nameMatcherWildcardsMatchTheWholeName", "[fs_util]") {
    const auto m = fs_util::name_matcher("*.TXT");
    CHECK(m("a.txt"));
    CHECK_FALSE(m("a.txt.bak"));
    const auto q = fs_util::name_matcher("file?.log");
    CHECK(q("file1.log"));
    CHECK_FALSE(q("file12.log"));
    CHECK(fs_util::name_matcher("a+b(*")("a+b(1)"));  // regex characters are literal
    CHECK(fs_util::name_matcher("a*b*c")("aXXbYYc"));
    CHECK_FALSE(fs_util::name_matcher("a*b*c")("aXXbYY"));
    CHECK(fs_util::name_matcher("*")(""));
}

TEST_CASE("isSameOrInside", "[fs_util]") {
    TempDir dir;
    CHECK(fs_util::is_same_or_inside(dir / "a/b", dir / "a"));
    CHECK(fs_util::is_same_or_inside(dir / "a", dir / "a"));
    CHECK(fs_util::is_same_or_inside(dir / "a/x/../b", dir / "a"));
    CHECK_FALSE(fs_util::is_same_or_inside(dir / "ab", dir / "a"));  // prefix of name is not inside
    CHECK_FALSE(fs_util::is_same_or_inside(dir / "a", dir / "a/b"));
    CHECK(fs_util::is_same_or_inside(dir / "a/b/", dir / "a"));
}

TEST_CASE("hiddenFollowsPlatformRules", "[fs_util]") {
    if (os::is_windows()) {
        SKIP("Linux rules");
    }
    TempDir dir;
    CHECK(fs_util::is_hidden(dir / ".x"));
    CHECK_FALSE(fs_util::is_hidden(dir / "x"));
    CHECK_FALSE(fs_util::is_junction(dir.path()));  // junctions only exist on Windows
}

TEST_CASE("displayNameOfRootIsItsPath", "[fs_util]") {
    TempDir dir;
    const fs::path root = dir.path().root_path();
    CHECK(fs_util::display_name(root) == fs_util::to_utf8(root));
    CHECK(fs_util::display_name(dir / "x") == "x");
    CHECK(fs_util::display_name(dir / "x" / "") == "x");
}

#ifdef _WIN32
TEST_CASE("names that are not valid Unicode convert without throwing on Windows", "[fs_util]") {
    // bytes that are not UTF-8 (a URI from another program) and an unpaired surrogate (a legal NTFS name)
    CHECK(fs_util::from_utf8("a\xFF").native() == std::wstring(L"a\xFFFD"));
    CHECK(fs_util::to_utf8(fs::path(std::wstring(L"a\xD800"))) == "a\xEF\xBF\xBD");
    CHECK(fs_util::to_utf8(fs_util::from_utf8("caf\xC3\xA9")) == "caf\xC3\xA9");
}
#endif
