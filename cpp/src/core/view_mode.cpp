#include "core/view_mode.h"
#include "core/chars.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>

#include "core/text.h"

namespace fileem::view {

namespace {

constexpr std::array<Info, kModeCount> kInfo = {{
    {"xl-icons", "Extra large icons", "mdi2v-view-agenda-outline", 192},
    {"large-icons", "Large icons", "mdi2v-view-grid-outline", 96},
    {"medium-icons", "Medium icons", "mdi2v-view-module-outline", 48},
    {"small-icons", "Small icons", "mdi2v-view-comfy-outline", 16},
    {"list", "List", "mdi2v-view-list-outline", 16},
    {"details", "Details", "mdi2t-table", 16},
    {"tiles", "Tiles", "mdi2v-view-dashboard-outline", 48},
    {"content", "Content", "mdi2v-view-stream-outline", 32},
}};

/// Java's Math.round: halves go up.
int round_half_up(double v) {
    return static_cast<int>(std::floor(v + 0.5));
}

}  // namespace

const Info& info(Mode m) {
    return kInfo[static_cast<std::size_t>(m)];
}

bool flows_in_columns(Mode m) {
    return m == Mode::List;
}

bool text_below_icon(Mode m) {
    return m == Mode::ExtraLargeIcons || m == Mode::LargeIcons || m == Mode::MediumIcons;
}

bool resizable(Mode m) {
    return m == Mode::ExtraLargeIcons || m == Mode::LargeIcons || m == Mode::MediumIcons || m == Mode::SmallIcons ||
           m == Mode::Tiles;
}

double min_steps(Mode m) {
    if (!resizable(m)) {
        return 0;
    }
    return std::min(0.0, std::log(static_cast<double>(kMinIcon) / info(m).icon_size) / std::log(kSizeStep));
}

double max_steps(Mode m) {
    if (!resizable(m)) {
        return 0;
    }
    return std::max(0.0, std::log(static_cast<double>(kMaxIcon) / info(m).icon_size) / std::log(kSizeStep));
}

double clamp_steps(Mode m, double steps) {
    // NaN stays NaN, as Java's Math.max/min: restore() drops it
    if (std::isnan(steps)) {
        return steps;
    }
    return std::max(min_steps(m), std::min(max_steps(m), steps));
}

int icon_size(Mode m, double steps) {
    if (!resizable(m)) {
        return info(m).icon_size;
    }
    return round_half_up(info(m).icon_size * std::pow(kSizeStep, clamp_steps(m, steps)));
}

bool can_resize(Mode m, double steps, int direction) {
    if (!resizable(m)) {
        return false;
    }
    return direction > 0 ? steps < max_steps(m) - 1e-6 : steps > min_steps(m) + 1e-6;
}

double steps_for_slider(Mode m, double position) {
    const double p = std::max(-1.0, std::min(1.0, position));
    return p < 0 ? -p * min_steps(m) : p * max_steps(m);
}

double slider_for_steps(Mode m, double steps) {
    const double s = clamp_steps(m, steps);
    if (s < 0) {
        return min_steps(m) == 0 ? 0 : -s / min_steps(m);
    }
    return max_steps(m) == 0 ? 0 : s / max_steps(m);
}

Mode by_id(std::string_view id) {
    for (Mode m : kAll) {
        if (id == info(m).id) {
            return m;
        }
    }
    return Mode::Details;
}

Mode step(Mode m, int direction) {
    const int sign = direction > 0 ? 1 : direction < 0 ? -1 : 0;
    const int i = std::max(0, std::min(kModeCount - 1, index(m) + sign));
    return kAll[static_cast<std::size_t>(i)];
}

double SizeSteps::get(Mode m) const {
    const auto it = steps_.find(index(m));
    return it == steps_.end() ? 0.0 : it->second;
}

void SizeSteps::set(Mode m, double steps) {
    const double s = clamp_steps(m, steps);
    if (std::abs(s) < 1e-6 || std::isnan(s)) {
        steps_.erase(index(m));
    } else {
        steps_[index(m)] = s;
    }
}

std::string SizeSteps::state() const {
    std::string out;
    for (const auto& [i, steps] : steps_) {
        char number[48];
        std::snprintf(number, sizeof number, "%.3f", steps);  // the C locale's point is not guaranteed: fix it
        std::string n = number;
        std::replace(n.begin(), n.end(), ',', '.');
        if (n.find('.') != std::string::npos) {
            while (n.back() == '0') {
                n.pop_back();
            }
            if (n.back() == '.') {
                n.pop_back();
            }
        }
        if (n == "-0") {
            n = "0";
        }
        out += (out.empty() ? "" : ",") + std::string(kInfo[static_cast<std::size_t>(i)].id) + ":" + n;
    }
    return out;
}

SizeSteps SizeSteps::restore(std::string_view state) {
    SizeSteps out;
    if (text::is_blank(state)) {
        return out;
    }
    std::size_t start = 0;
    while (start <= state.size()) {
        const auto comma = state.find(',', start);
        const std::string_view part = state.substr(start, comma == std::string_view::npos ? comma : comma - start);
        start = comma == std::string_view::npos ? state.size() + 1 : comma + 1;
        const auto colon = part.find(':');
        if (colon == std::string_view::npos || part.find(':', colon + 1) != std::string_view::npos) {
            continue;  // Java: split(":") must give exactly two parts
        }
        const std::string id = text::strip(part.substr(0, colon));
        std::string number = text::strip(part.substr(colon + 1));
        if (number.empty()) {
            continue;
        }
        if (number.front() == '+') {
            number.erase(0, 1);
        }
        const Mode m = by_id(id);
        double value = 0;
        const auto parsed = fileem::chars::from_chars(number.data(), number.data() + number.size(), value);
        if (parsed.ec != std::errc() || parsed.ptr != number.data() + number.size()) {
            continue;
        }
        const double steps = clamp_steps(m, value);
        if (resizable(m) && id == info(m).id && std::abs(steps) > 1e-6 && std::isfinite(steps)) {
            out.steps_[index(m)] = steps;
        }
    }
    return out;
}

}  // namespace fileem::view
