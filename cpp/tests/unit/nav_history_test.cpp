// Tests of the tab history (Java FileTab.pushHistory / back / forward).
#include "core/nav_history.h"

#include <catch2/catch_test_macros.hpp>

using namespace fileem;
namespace fs = std::filesystem;

TEST_CASE("history goes back and forward", "[history]") {
    NavHistory h;
    CHECK_FALSE(h.can_go_back());
    h.push("/a");
    h.push("/b");
    h.push("/c");
    CHECK(h.can_go_back());
    CHECK_FALSE(h.can_go_forward());
    CHECK(h.back_target() == fs::path("/b"));
    h.step(-1);
    CHECK(h.can_go_forward());
    CHECK(h.forward_target() == fs::path("/c"));
    CHECK(h.back_target() == fs::path("/a"));
}

TEST_CASE("opening a folder drops what lay ahead, the same folder twice is one entry", "[history]") {
    NavHistory h;
    h.push("/a");
    h.push("/b");
    h.push("/b");
    CHECK(h.size() == 2);
    h.step(-1);
    h.push("/x");
    CHECK(h.size() == 2);
    CHECK_FALSE(h.can_go_forward());
    CHECK(h.back_target() == fs::path("/a"));
}

TEST_CASE("history keeps at most 100 folders", "[history]") {
    NavHistory h;
    for (int i = 0; i < 150; ++i) {
        h.push("/d" + std::to_string(i));
    }
    CHECK(h.size() == NavHistory::kMax);
    CHECK(h.back_target() == fs::path("/d148"));
}
