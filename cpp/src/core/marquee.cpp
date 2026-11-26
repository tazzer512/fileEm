#include "core/marquee.h"

#include <algorithm>
#include <cmath>

namespace fileem::marquee {

Rows rows_between(double anchor_y, double mouse_y, double row_height, int count) {
    if (row_height <= 0 || count <= 0) {
        return {};
    }
    const double lo_y = std::min(anchor_y, mouse_y);
    const double hi_y = std::max(anchor_y, mouse_y);
    if (hi_y < 0) {
        return {};  // the box is above the first row
    }
    const int lo = static_cast<int>(std::floor(std::max(0.0, lo_y) / row_height));
    const int hi = std::min(count - 1, static_cast<int>(std::floor(hi_y / row_height)));
    if (lo > hi) {
        return {};
    }
    return {lo, hi};
}

int focus_row(double mouse_y, double row_height, int count) {
    if (row_height <= 0 || count <= 0) {
        return -1;
    }
    return std::min(count - 1, static_cast<int>(std::floor(std::max(0.0, mouse_y) / row_height)));
}

std::vector<bool> selection(const std::vector<bool>& base, const Rows& rows, bool toggle) {
    std::vector<bool> out = base;
    if (rows.empty()) {
        return out;
    }
    if (out.size() <= static_cast<std::size_t>(rows.hi)) {
        out.resize(static_cast<std::size_t>(rows.hi) + 1, false);
    }
    for (int i = rows.lo; i <= rows.hi; ++i) {
        const auto k = static_cast<std::size_t>(i);
        out[k] = toggle ? !out[k] : true;
    }
    return out;
}

double scroll_step(double mouse_y, double top, double bottom) {
    const double dy = mouse_y < top ? mouse_y - top : mouse_y > bottom ? mouse_y - bottom : 0.0;
    return std::max(-40.0, std::min(40.0, dy / 2));
}

}  // namespace fileem::marquee
