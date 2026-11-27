// Tests of the view modes and the item size arithmetic (Java ViewMode, FileTab.sizeStepsState /
// restoreSizeSteps) and of the grid geometry (the Rust grid.rs tests, FileGrid's numbers).
#include "core/grid_layout.h"
#include "core/view_mode.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <cmath>
#include <limits>

using namespace fileem;
using Catch::Approx;
using view::Mode;

TEST_CASE("the eight views come in Explorer's order with their own icon sizes", "[view]") {
    CHECK(view::kModeCount == 8);
    std::vector<std::string> ids;
    for (Mode m : view::kAll) {
        ids.push_back(view::info(m).id);
    }
    CHECK(ids == std::vector<std::string>{"xl-icons", "large-icons", "medium-icons", "small-icons", "list", "details",
                                          "tiles", "content"});
    CHECK(view::info(Mode::ExtraLargeIcons).icon_size == 192);
    CHECK(view::info(Mode::LargeIcons).icon_size == 96);
    CHECK(view::info(Mode::Tiles).icon_size == 48);
    CHECK(std::string(view::info(Mode::Details).label) == "Details");
    CHECK(view::by_id("tiles") == Mode::Tiles);
    CHECK(view::by_id("nonsense") == Mode::Details);
    CHECK(view::by_id("") == Mode::Details);
    CHECK(view::step(Mode::Details, -1) == Mode::List);
    CHECK(view::step(Mode::Details, +1) == Mode::Tiles);
    CHECK(view::step(Mode::ExtraLargeIcons, -1) == Mode::ExtraLargeIcons);
    CHECK(view::step(Mode::Content, +1) == Mode::Content);
}

TEST_CASE("only the icon views and Tiles resize; the layout flags per view", "[view]") {
    for (Mode m : view::kAll) {
        const bool sizable = m == Mode::ExtraLargeIcons || m == Mode::LargeIcons || m == Mode::MediumIcons ||
                             m == Mode::SmallIcons || m == Mode::Tiles;
        CHECK(view::resizable(m) == sizable);
        CHECK(view::flows_in_columns(m) == (m == Mode::List));
        CHECK(view::text_below_icon(m) ==
              (m == Mode::ExtraLargeIcons || m == Mode::LargeIcons || m == Mode::MediumIcons));
        if (!sizable) {
            CHECK(view::icon_size(m, 3) == view::info(m).icon_size);
            CHECK_FALSE(view::can_resize(m, 0, 1));
        }
    }
}

TEST_CASE("+ and - scale the icons by 25% within 16 to 320 px", "[view]") {
    CHECK(view::icon_size(Mode::LargeIcons, 0) == 96);
    CHECK(view::icon_size(Mode::LargeIcons, 1) == 120);
    CHECK(view::icon_size(Mode::LargeIcons, -1) == 77);  // 76.8
    CHECK(view::icon_size(Mode::Tiles, 1) == 60);
    CHECK(view::icon_size(Mode::Tiles, -1) == 38);  // 38.4
    CHECK(view::icon_size(Mode::LargeIcons, 100) == 320);
    CHECK(view::icon_size(Mode::LargeIcons, -100) == 16);
    CHECK(view::icon_size(Mode::SmallIcons, -1) == 16);
    CHECK(view::min_steps(Mode::SmallIcons) == 0.0);
    CHECK(view::max_steps(Mode::SmallIcons) > 0);
    CHECK(view::max_steps(Mode::ExtraLargeIcons) == Approx(std::log(320.0 / 192) / std::log(1.25)));
    CHECK(view::min_steps(Mode::LargeIcons) == Approx(std::log(16.0 / 96) / std::log(1.25)));
}

TEST_CASE("a size button can grow or shrink only while there is room", "[view]") {
    CHECK(view::can_resize(Mode::LargeIcons, 0, 1));
    CHECK(view::can_resize(Mode::LargeIcons, 0, -1));
    CHECK_FALSE(view::can_resize(Mode::SmallIcons, 0, -1));
    CHECK_FALSE(view::can_resize(Mode::LargeIcons, view::max_steps(Mode::LargeIcons), 1));
    CHECK(view::can_resize(Mode::LargeIcons, view::max_steps(Mode::LargeIcons), -1));
    CHECK_FALSE(view::can_resize(Mode::LargeIcons, view::min_steps(Mode::LargeIcons), -1));
}

TEST_CASE("the slider's middle is the view's own size and each half runs to its limit", "[view]") {
    for (Mode m : {Mode::LargeIcons, Mode::SmallIcons, Mode::Tiles, Mode::ExtraLargeIcons}) {
        CHECK(view::steps_for_slider(m, 0) == 0.0);
        CHECK(view::steps_for_slider(m, 1) == Approx(view::max_steps(m)));
        CHECK(view::steps_for_slider(m, -1) == Approx(view::min_steps(m)));
        CHECK(view::icon_size(m, view::steps_for_slider(m, 1)) == 320);
        CHECK(view::icon_size(m, view::steps_for_slider(m, -1)) == 16);
        for (double p : {-1.0, -0.4, 0.0, 0.25, 0.9, 1.0}) {
            CHECK(view::slider_for_steps(m, view::steps_for_slider(m, p)) == Approx(m == Mode::SmallIcons && p < 0 ? 0 : p));
        }
    }
    CHECK(view::steps_for_slider(Mode::LargeIcons, 5) == Approx(view::max_steps(Mode::LargeIcons)));  // clamped
    CHECK(view::slider_for_steps(Mode::LargeIcons, 1000) == Approx(1.0));
}

TEST_CASE("a tab's sizes are saved in the Java format", "[view]") {
    view::SizeSteps s;
    CHECK(s.empty());
    CHECK(s.state() == "");
    s.set(Mode::Tiles, -0.5);
    s.set(Mode::LargeIcons, 2);
    CHECK(s.state() == "large-icons:2,tiles:-0.5");  // in the views' order
    s.set(Mode::LargeIcons, 1.23456);
    CHECK(s.state() == "large-icons:1.235,tiles:-0.5");
    s.set(Mode::Tiles, 0);  // its own size: forgotten
    CHECK(s.state() == "large-icons:1.235");
    s.set(Mode::Details, 2);  // cannot be sized
    CHECK(s.get(Mode::Details) == 0.0);
    CHECK(s.get(Mode::LargeIcons) == Approx(1.23456));
    s.set(Mode::LargeIcons, 99);
    CHECK(s.get(Mode::LargeIcons) == Approx(view::max_steps(Mode::LargeIcons)));
}

TEST_CASE("sizes come back from the session; garbage and what cannot be sized are skipped", "[view]") {
    const auto s = view::SizeSteps::restore("large-icons:2, tiles:-0.5 ,details:3,nonsense:1,tiles2:1,list:1");
    CHECK(s.get(Mode::LargeIcons) == 2.0);
    CHECK(s.get(Mode::Tiles) == -0.5);
    CHECK(s.get(Mode::Details) == 0.0);
    CHECK(s.state() == "large-icons:2,tiles:-0.5");
    CHECK(view::SizeSteps::restore("").empty());
    CHECK(view::SizeSteps::restore("   ").empty());
    CHECK(view::SizeSteps::restore("large-icons").empty());
    CHECK(view::SizeSteps::restore("large-icons:").empty());
    CHECK(view::SizeSteps::restore("large-icons:abc").empty());
    CHECK(view::SizeSteps::restore("large-icons:1:2").empty());
    CHECK(view::SizeSteps::restore("large-icons:nan").empty());
    CHECK(view::SizeSteps::restore("large-icons:inf").get(Mode::LargeIcons) == Approx(view::max_steps(Mode::LargeIcons)));
    CHECK(view::SizeSteps::restore("large-icons:0").empty());
    CHECK(view::SizeSteps::restore("large-icons:99").get(Mode::LargeIcons) == Approx(view::max_steps(Mode::LargeIcons)));
    CHECK(view::SizeSteps::restore("large-icons:+1").get(Mode::LargeIcons) == 1.0);
    // a state round trips
    view::SizeSteps a;
    a.set(Mode::ExtraLargeIcons, 0.777);
    a.set(Mode::SmallIcons, 3);
    CHECK(view::SizeSteps::restore(a.state()).state() == a.state());
}

namespace {

grid::Layout layout(Mode m, std::size_t count, double w = 600, double h = 400, double list_col = 200) {
    return grid::Layout::compute(m, view::info(m).icon_size, w, h, count, list_col, 14);
}

}  // namespace

TEST_CASE("icons fill rows and leave room for the bar only when the items overflow", "[grid]") {
    const auto few = layout(Mode::LargeIcons, 3);
    CHECK(few.cell_w == 124);
    CHECK(few.cell_h == 146);
    CHECK(few.lanes == 4);  // (600 - 12) / 124
    CHECK(few.view_w == 600);
    const auto many = layout(Mode::LargeIcons, 40);
    CHECK(many.view_w == 600 - 14);
    CHECK(many.lanes == 4);
    CHECK(many.content_len() == 2 * grid::kPad + 10 * 146);
    CHECK(many.slot(5) == std::pair(grid::kPad + 124, grid::kPad + 146));
    // a bigger size grows the cell by the icon's change, the text area stays
    const auto big = grid::Layout::compute(Mode::LargeIcons, 120, 600, 400, 3, 200, 14);
    CHECK(big.cell_w == 148);
    CHECK(big.cell_h == 170);
    CHECK(grid::Layout::compute(Mode::SmallIcons, 16, 600, 400, 3, 200, 14).cell_h == 24);
    CHECK(grid::Layout::compute(Mode::Tiles, 30, 600, 400, 3, 200, 14).cell_h == 56);  // three lines of text
}

TEST_CASE("List fills columns and Content spans the width", "[grid]") {
    const auto list = layout(Mode::List, 40);
    CHECK(list.columns());
    CHECK(list.lanes == static_cast<int>((400.0 - 14 - 2 * grid::kPad) / 24));  // a horizontal bar
    CHECK(list.slot(static_cast<std::size_t>(list.lanes) + 1) == std::pair(grid::kPad + 200, grid::kPad + 24));
    CHECK(list.index_at(grid::kPad + 210, grid::kPad + 30) == std::optional<std::size_t>(list.lanes + 1));
    CHECK_FALSE(list.index_at(grid::kPad + 10, grid::kPad + list.lanes * 24.0 + 2));  // below the last lane
    const auto content = layout(Mode::Content, 3);
    CHECK(content.cell_w == 600 - 2 * grid::kPad);
    CHECK(content.lanes == 1);
    CHECK(grid::list_width(7) == 140);
    CHECK(grid::list_width(200) == 238);
    CHECK(grid::list_width(1400) == 420);
}

TEST_CASE("List measures the roughly widest names only", "[grid]") {
    CHECK(grid::rough_width("WWWW") > grid::rough_width("iiiiiiii"));
    CHECK(grid::rough_width("\xE5\x86\x99\xE7\x9C\x9F") > grid::rough_width("ab"));  // CJK
    std::vector<std::string> names;
    for (int i = 0; i < 100; ++i) {
        names.push_back("document " + std::to_string(1000 + i));
    }
    names.push_back("iiiiiiiiiiiiiiiiiiii");
    names.push_back("MMMMMMMMMMMMMMMM");
    const auto picked = grid::names_to_measure(names);
    CHECK(picked.size() == grid::kMeasuredNames);
    CHECK(picked[0] == "MMMMMMMMMMMMMMMM");  // widest first
    CHECK(std::find(picked.begin(), picked.end(), "iiiiiiiiiiiiiiiiiiii") == picked.end());  // more letters, narrow ones
    CHECK(grid::names_to_measure({"b", "a"}) == std::vector<std::string>{"a", "b"});
}

TEST_CASE("points find items and empty space", "[grid]") {
    const auto g = layout(Mode::LargeIcons, 6);
    using O = std::optional<std::size_t>;
    CHECK(g.index_at(grid::kPad + 1, grid::kPad + 1) == O(0));
    CHECK(g.index_at(grid::kPad + 130, grid::kPad + 150) == O(5));
    CHECK_FALSE(g.index_at(grid::kPad + 250, grid::kPad + 150));  // past the last item
    CHECK_FALSE(g.index_at(grid::kPad + 4 * 124 + 2, grid::kPad + 1));  // right of the last lane
    CHECK_FALSE(g.index_at(2, 20));  // in the padding
}

TEST_CASE("a box touches the slots it overlaps", "[grid]") {
    const auto g = layout(Mode::LargeIcons, 6);
    using V = std::vector<std::size_t>;
    const double p = grid::kPad;
    CHECK(g.box_hits({p + 380, p + 200}, {p + 250, p + 100}) == V{2, 3});  // from right of item 5 into item 2
    CHECK(g.box_hits({p + 1, p + 1}, {p + 130, p + 150}) == V{0, 1, 4, 5});
    CHECK(g.box_hits({0, 0}, {2, 2}).empty());  // only the padding
    const auto list = layout(Mode::List, 40);
    const auto lanes = static_cast<std::size_t>(list.lanes);
    CHECK(list.box_hits({p + 1, p + 1}, {p + 201, p + 25}) == V{0, 1, lanes, lanes + 1});
    // a box far past the end costs nothing and finds nothing there
    CHECK(g.box_hits({p, p}, {1e9, 1e9}) == V{0, 1, 2, 3, 4, 5});
}

TEST_CASE("keys follow the layout and stop at the edges", "[grid]") {
    const auto g = layout(Mode::MediumIcons, 40);
    CHECK(g.lanes == 6);  // (586 - 12) / 92
    CHECK(g.target(grid::Move::Right, 10) == 11);
    CHECK(g.target(grid::Move::Down, 10) == 16);
    CHECK(g.target(grid::Move::Up, 10) == 4);
    CHECK(g.target(grid::Move::Up, 2) == 0);
    CHECK(g.target(grid::Move::PageDown, 0) == 4 * 6);  // four rows of 98 in view
    CHECK(g.target(grid::Move::Down, 38) == 39);  // from a full row to a shorter last row: the last item
    CHECK(g.target(grid::Move::End, 3) == 39);
    CHECK(g.target(grid::Move::Home, 30) == 0);
    CHECK(g.target(grid::Move::Left, 0) == 0);
    CHECK(g.target(grid::Move::Right, -1) == 0);  // nothing focused yet
    const auto list = layout(Mode::List, 40);
    CHECK(list.target(grid::Move::Down, 5) == 6);  // List runs down the columns
    CHECK(list.target(grid::Move::Right, 5) == 5 + list.lanes);
    CHECK(layout(Mode::List, 0).target(grid::Move::Down, -1) == -1);
}

TEST_CASE("the visible items follow the scroll offset", "[grid]") {
    const auto g = layout(Mode::LargeIcons, 400);  // 4 lanes, rows of 146, 386 px view height
    const auto first = g.visible(0);
    CHECK(first.first == 0);
    CHECK(first.second == (2 + 1) * 4 - 1);  // rows 0..2 are in view
    const auto later = g.visible(10 * 146.0);
    CHECK(later.first == 9 * 4);  // a partly shown row above
    CHECK(later.second < 400);
    CHECK(g.visible(1e9).second == 399);
    CHECK(layout(Mode::LargeIcons, 0).visible(0).second < layout(Mode::LargeIcons, 0).visible(0).first);
    // showing an item scrolls just enough
    CHECK(g.offset_to_show(0, 0) == 0);
    CHECK(g.offset_to_show(0, 500) == 0);
    const double down = g.offset_to_show(40, 0);  // row 10
    CHECK(down > 0);
    CHECK(g.offset_to_show(40, down) == down);
    CHECK(g.offset_to_show(399, 0) == g.max_scroll());
}
