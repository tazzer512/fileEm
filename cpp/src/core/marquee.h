#pragma once
// The arithmetic of the selection box (port of Marquee): rows are tracked in content coordinates
// (row index x row height), so the box stays anchored to the row it started on while the list
// scrolls. Toolkit-free.

#include <vector>

namespace fileem::marquee {

/// The rows the box touches: `lo`..`hi`, none when `hi < lo`.
struct Rows {
    int lo = 0;
    int hi = -1;
    bool empty() const { return hi < lo; }
    bool operator==(const Rows& o) const { return lo == o.lo && hi == o.hi; }
};

/// The rows between the anchor and the mouse (both content y), out of `count` rows of `row_height`.
Rows rows_between(double anchor_y, double mouse_y, double row_height, int count);

/// The row that takes the focus: the one under the mouse, kept inside the list; -1 for no rows.
int focus_row(double mouse_y, double row_height, int count);

/// The selection while the box is drawn: `base` (the selection when the press started, only kept
/// with Shift or Ctrl) plus the touched rows, or with `toggle` (Ctrl) flipped by them.
std::vector<bool> selection(const std::vector<bool>& base, const Rows& rows, bool toggle);

/// How far the list scrolls per tick while the mouse is `mouse_y` and the list shows `top`..`bottom`
/// (negative: up); 0 inside. Half the distance, at most 40 pixels.
double scroll_step(double mouse_y, double top, double bottom);

}  // namespace fileem::marquee
