// A session file written by the Java app (Session.save, JDK 28) loads here, and what we write
// has the same format. tests/data/java_session.properties was produced by running the real
// com.fileem.Session class (see tests/data/README in CPP.md), not written by hand.
#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

#include "core/bookmarks.h"
#include "core/search_history.h"
#include "core/session.h"
#include "temp_dir.h"

using namespace fileem;
using fileem::testing::TempDir;
namespace fs = std::filesystem;

namespace {

const fs::path kSample = fs::path(FILEEM_TEST_DATA) / "java_session.properties";

std::string read_all(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    std::ostringstream out;
    out << in.rdbuf();
    return out.str();
}

// The file without its two header lines (comment and date, which differ per writer).
std::string body(const std::string& text) {
    const auto first = text.find('\n');
    const auto second = text.find('\n', first + 1);
    return text.substr(second + 1);
}

}  // namespace

TEST_CASE("a session written by the Java app loads", "[java_compat]") {
    REQUIRE(fs::is_regular_file(kSample));
    auto s = Session::load(kSample);
    CHECK(s->get_int("window.x", 0) == 100);
    CHECK(s->get_double("window.width", 0) == 1280.5);
    CHECK(s->get_double("window.height", 0) == 800.0);
    CHECK(s->get_bool("dual", false));
    CHECK_FALSE(s->get_bool("showHidden", true));
    CHECK(s->get("theme.name") == "windows 11");
    CHECK(s->get("left.tab.0") == "/home/user/My Documents/\xC3\xBCn\xC3\xAF");
    CHECK(s->get("left.tab.1") == "C:\\Users\\arjen\\Documents");
    CHECK(s->get("right.tab.0") == "/tmp/\xF0\x9F\x98\x80 party");
    CHECK(s->get("future.setting") == "kept by every version");
    CHECK(s->get("weird key: with=chars #!") == "  leading spaces, tab\there, line1\nline2, = : # ! \\ end ");
    CHECK(s->get("empty") == "");
    CHECK(s->get("search.history.0") == "*.jpg !*.tmp");
    CHECK(s->get("search.history.1") == "report \"final draft\"");
    CHECK(s->get("search.history.2") == "\xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E*");

    SearchHistory history(*s);
    CHECK(history.items().size() == 3);
    Bookmarks bookmarks(*s);
    REQUIRE(bookmarks.items().size() == 3);
    CHECK(bookmarks.items()[0].name == "Projects");
    CHECK(bookmarks.items()[1].name == "Music \xC3\xA9t\xC3\xA9");  // stripped
#ifndef _WIN32
    CHECK(bookmarks.items()[0].path == "/home/user/projects");
#endif
}

TEST_CASE("loading and saving the Java file writes the same entries in the same format", "[java_compat]") {
    TempDir dir;
    const auto copy = dir / "session.properties";
    fs::copy_file(kSample, copy);
    auto s = Session::load(copy);
    s->put("window.x", "100");  // same value: unchanged
    s->put("touched", "1");
    s->remove_prefix("touched");
    s->save();
    // nothing changed since the load, but the first save always writes; the body matches the Java
    // file byte for byte (same escapes, same key order, UTF-8 raw)
    CHECK(body(read_all(copy)) == body(read_all(kSample)));
    CHECK(read_all(copy).rfind("#fileEm session\n#", 0) == 0);
}

TEST_CASE("a file we write round trips through the parser with every escape", "[java_compat]") {
    TempDir dir;
    const auto file = dir / "out.properties";
    auto s = Session::load(file);
    s->put("a key:with=special #chars!", " \t\n\r\f=:#!\\\xE2\x82\xAC\xF0\x9F\x98\x80 ");
    s->put("", "empty key");
    s->save();
    auto again = Session::load(file);
    CHECK(again->get("a key:with=special #chars!") == " \t\n\r\f=:#!\\\xE2\x82\xAC\xF0\x9F\x98\x80 ");
    CHECK(again->get("") == "empty key");
}
