#pragma once
// The layout of the grid views, every view but Details (the geometry of Java's FileGrid): items sit in
// fixed slots of cell_w x cell_h; List fills columns top to bottom and scrolls sideways, the other views
// fill rows. Coordinates are content coordinates (0,0 is the content's top left, scrolling not
// subtracted). Toolkit-free; the widget draws what this says and asks it for keys, clicks and the box.

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "core/view_mode.h"

namespace fileem::grid {

/// Space around the items.
inline constexpr double kPad = 6;
/// List measures this many names (the roughly widest ones); not every name of a big folder.
inline constexpr std::size_t kMeasuredNames = 32;

/// A key that moves the focus.
enum class Move { Left, Right, Up, Down, PageUp, PageDown, Home, End };

/// A name's width in the UI font, roughly: narrow and wide letters, capitals and East Asian characters
/// weigh differently, which is enough to find the names worth measuring.
double rough_width(std::string_view name_utf8);
/// The names List measures to size its columns: the kMeasuredNames roughly widest ones, widest first.
std::vector<std::string> names_to_measure(const std::vector<std::string>& names);
/// List's column width for names whose widest one is `text_width` wide: plus icon and padding, within 140-420.
double list_width(double text_width);

struct Layout {
    view::Mode mode = view::Mode::LargeIcons;
    int icon = 96;
    double cell_w = 0;
    double cell_h = 0;
    /// Slots across the non-scrolling axis: columns (rows flow) or rows (List).
    int lanes = 1;
    /// The part of the grid items are placed in (the scroll bar's room left out).
    double view_w = 0;
    double view_h = 0;
    std::size_t count = 0;

    /// Lays out `count` items with icons of `icon` px in `width` x `height`; `list_col` is List's column
    /// width (see list_width), `bar` the scroll bar's thickness, left out only when the content overflows.
    static Layout compute(view::Mode mode, int icon, double width, double height, std::size_t count, double list_col,
                          double bar);

    bool columns() const { return view::flows_in_columns(mode); }
    /// The size of one line of slots along the scroll axis.
    double along() const { return columns() ? cell_w : cell_h; }
    /// The viewport's size along the scroll axis, and the content's length.
    double view_along() const { return columns() ? view_w : view_h; }
    double content_len() const;
    /// How far the content can scroll.
    double max_scroll() const;
    /// The top left of item i's slot (content coordinates).
    std::pair<double, double> slot(std::size_t i) const;
    /// The item at a content point, or nullopt for empty space.
    std::optional<std::size_t> index_at(double x, double y) const;
    /// The items a box between two content points touches, ascending.
    std::vector<std::size_t> box_hits(std::pair<double, double> a, std::pair<double, double> b) const;
    /// The items whose slots are (partly) in view at scroll offset `offset`: first..last, empty when last < first.
    std::pair<long, long> visible(double offset) const;
    /// The offset that shows item i with the least scrolling from `offset`.
    double offset_to_show(std::size_t i, double offset) const;
    /// Where a key moves the focus from `current` (-1: none) among the items; stays inside 0..count-1.
    long target(Move key, long current) const;
};

}  // namespace fileem::grid
