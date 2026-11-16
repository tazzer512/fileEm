// Tests of the status line and the type-ahead (Java FileTab.updateStatus / typeAhead).
#include "core/list_status.h"

#include <catch2/catch_test_macros.hpp>

using namespace fileem;
using namespace std::chrono_literals;

TEST_CASE("the status line counts items, hidden and filtered ones", "[status]") {
    list_status::Counts c;
    c.shown = 1;
    c.all = 1;
    CHECK(list_status::text(c) == "1 item");
    c.shown = 2;
    c.all = 3;
    CHECK(list_status::text(c) == "2 items (1 hidden)");
    c.filtering = true;
    CHECK(list_status::text(c) == "2 items (1 filtered out)");
    c.shown = 1234;
    c.all = 1234;
    CHECK(list_status::text(c) == "1,234 items");
}

TEST_CASE("the status line names the selection and the free space", "[status]") {
    list_status::Counts c;
    c.shown = 3;
    c.all = 3;
    c.selected = 2;
    c.selected_bytes = 1536;
    c.free = 2048;
    CHECK(list_status::text(c) == "3 items     2 selected  \xC2\xB7  1.50 KB     2.00 KB free");
    c.selected_bytes = 0;  // only folders selected
    c.free = -1;
    CHECK(list_status::text(c) == "3 items     2 selected");
}

TEST_CASE("type-ahead joins letters typed within a second", "[status]") {
    TypeAhead t;
    const auto t0 = TypeAhead::Clock::time_point{} + 100s;
    CHECK(t.type("b", t0) == "b");
    CHECK(t.type("r", t0 + 500ms) == "br");
    CHECK(t.active(t0 + 900ms));
    CHECK(t.type("a", t0 + 3s) == "a");  // too late: a new name
    CHECK_FALSE(t.active(t0 + 5s));
}

TEST_CASE("a space only continues a typed name", "[status]") {
    TypeAhead t;
    const auto t0 = TypeAhead::Clock::time_point{} + 100s;
    CHECK(t.type(" ", t0).empty());
    CHECK(t.type("m", t0 + 10ms) == "m");
    CHECK(t.type(" ", t0 + 20ms) == "m ");
    t.reset();
    CHECK_FALSE(t.active(t0 + 30ms));
}
