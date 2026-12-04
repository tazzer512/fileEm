// Port of SearchHistoryTest.
#include "core/search_history.h"

#include <catch2/catch_test_macros.hpp>
#include <fstream>
#include <string>
#include <vector>

#include "temp_dir.h"

using namespace fileem;
using fileem::testing::TempDir;
using Names = std::vector<std::string>;

TEST_CASE("newestFirstAndAPatternUsedAgainMovesUp", "[search_history]") {
    TempDir dir;
    auto session = Session::load(dir / "s.properties");
    SearchHistory h(*session);
    CHECK(h.items().empty());
    h.add("*.jpg");
    h.add("  a*.* !*.mp3 ");
    h.add("");
    h.add("   ");
    CHECK(h.items() == Names{"a*.* !*.mp3", "*.jpg"});  // trimmed, blanks ignored
    h.add("*.jpg");
    CHECK(h.items() == Names{"*.jpg", "a*.* !*.mp3"});  // no duplicates
    h.add("*.JPG");
    CHECK(h.items() == Names{"*.JPG", "*.jpg", "a*.* !*.mp3"});  // as typed: case is kept apart
}

TEST_CASE("keepsTheLast15", "[search_history]") {
    TempDir dir;
    auto session = Session::load(dir / "s.properties");
    SearchHistory h(*session);
    for (int i = 1; i <= 20; ++i) {
        h.add("p" + std::to_string(i));
    }
    REQUIRE(h.items().size() == 15);
    CHECK(h.items().front() == "p20");
    CHECK(h.items().back() == "p6");
}

TEST_CASE("survivesARestartThroughTheSession", "[search_history]") {
    TempDir dir;
    const auto file = dir / "s.properties";
    auto session = Session::load(file);
    SearchHistory h(*session);
    for (int i = 1; i <= 17; ++i) {
        h.add("p" + std::to_string(i));
    }
    h.add("p3 \"with space\"");
    session->save();
    CHECK(h.items() == SearchHistory(*Session::load(file)).items());

    // a hand-edited or damaged file: duplicates and blanks are dropped, the rest kept in order
    std::ofstream(file, std::ios::binary)
        << "search.history.0=b\nsearch.history.1=\nsearch.history.2=b\nsearch.history.3=a\n";
    CHECK(SearchHistory(*Session::load(file)).items() == Names{"b", "a"});
}

TEST_CASE("another key prefix keeps its own list: the Run command history (C++ only)", "[search_history]") {
    TempDir dir;
    auto session = Session::load(dir / "s.properties");
    SearchHistory search(*session);
    SearchHistory run(*session, "run.history.");
    search.add("*.jpg");
    run.add("htop");
    run.add(" wc -l ");
    CHECK(search.items() == Names{"*.jpg"});
    CHECK(run.items() == Names{"wc -l", "htop"});
    CHECK(session->get("run.history.0") == "wc -l");
    CHECK(session->get("search.history.0") == "*.jpg");
    CHECK(!session->get("search.history.1"));
    CHECK(SearchHistory(*session, "run.history.").items() == Names{"wc -l", "htop"});  // read back
}
