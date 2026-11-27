#include "core/grid_layout.h"

#include <algorithm>
#include <cmath>

#include "core/text.h"

namespace fileem::grid {

namespace {

/// Average width of a character of the UI font, to pick the names to measure.
constexpr double kCharWidth = 7.0;
/// List's room around a name: icon (6 + 16), the gap, the right inset (16 + 6 + 16 as Java adds up).
constexpr double kListExtra = 38.0;

}  // namespace

double rough_width(std::string_view name) {
    double em = 0;
    for (const char32_t c : text::decode(name)) {
        switch (c) {
            case 'i': case 'l': case 'j': case 't': case 'f': case 'r': case 'I': case '!': case '.': case ',':
            case '\'': case '|': case ':': case ';': case ' ':
                em += 0.5;
                break;
            case 'm': case 'w': case 'M': case 'W': case '@':
                em += 1.5;
                break;
            default:
                if (c >= 'A' && c <= 'Z') {
                    em += 1.2;
                } else if (c >= 0x2e80) {
                    em += 2.0;
                } else {
                    em += 1.0;
                }
        }
    }
    return em * kCharWidth;
}

std::vector<std::string> names_to_measure(const std::vector<std::string>& names) {
    std::vector<std::pair<double, std::string>> all;
    all.reserve(names.size());
    for (const std::string& n : names) {
        all.emplace_back(rough_width(n), n);
    }
    const auto widest_first = [](const auto& a, const auto& b) {
        return a.first != b.first ? a.first > b.first : a.second < b.second;
    };
    if (all.size() > kMeasuredNames) {
        std::nth_element(all.begin(), all.begin() + static_cast<std::ptrdiff_t>(kMeasuredNames - 1), all.end(),
                         widest_first);
        all.resize(kMeasuredNames);
    }
    std::sort(all.begin(), all.end(), widest_first);
    std::vector<std::string> out;
    out.reserve(all.size());
    for (auto& [w, n] : all) {
        static_cast<void>(w);
        out.push_back(std::move(n));
    }
    return out;
}

double list_width(double text_width) {
    return std::max(140.0, std::min(420.0, text_width + kListExtra));
}

Layout Layout::compute(view::Mode mode, int icon, double width, double height, std::size_t count, double list_col,
                       double bar) {
    Layout g;
    g.mode = mode;
    g.icon = icon;
    g.count = count;
    g.view_w = std::max(0.0, width);
    g.view_h = std::max(0.0, height);
    const auto measure = [&](double w) {
        switch (mode) {
            case view::Mode::ExtraLargeIcons: g.cell_w = 228; g.cell_h = 244; break;
            case view::Mode::LargeIcons: g.cell_w = 124; g.cell_h = 146; break;
            case view::Mode::MediumIcons: g.cell_w = 92; g.cell_h = 98; break;
            case view::Mode::SmallIcons: g.cell_w = 220; g.cell_h = 24; break;
            case view::Mode::List: g.cell_w = list_col; g.cell_h = 24; break;
            case view::Mode::Tiles: g.cell_w = 264; g.cell_h = 64; break;
            case view::Mode::Content: g.cell_w = std::max(200.0, w - 2 * kPad); g.cell_h = 56; break;
            case view::Mode::Details: g.cell_w = 0; g.cell_h = 24; break;
        }
        if (view::resizable(mode)) {
            const double delta = icon - view::info(mode).icon_size;  // the text area keeps its size
            g.cell_w += delta;
            g.cell_h += delta;
            if (mode == view::Mode::Tiles) {
                g.cell_h = std::max(g.cell_h, 56.0);  // three lines of text
            } else if (mode == view::Mode::SmallIcons) {
                g.cell_h = std::max(g.cell_h, 24.0);
            }
        }
    };
    const auto lanes = [&] {
        const double across = g.columns() ? g.view_h : g.view_w;
        const double slot = g.columns() ? g.cell_h : g.cell_w;
        g.lanes = slot > 0 ? std::max(1, static_cast<int>(std::floor((across - 2 * kPad) / slot))) : 1;
    };
    measure(width);
    lanes();
    // room for the scroll bar only when the content overflows
    if (g.content_len() > g.view_along()) {
        if (g.columns()) {
            g.view_h = std::max(0.0, height - bar);
        } else {
            g.view_w = std::max(0.0, width - bar);
            measure(g.view_w);
        }
        lanes();
    }
    return g;
}

double Layout::content_len() const {
    const std::size_t per = static_cast<std::size_t>(std::max(1, lanes));
    const std::size_t lines = (count + per - 1) / per;
    return 2 * kPad + static_cast<double>(lines) * along();
}

double Layout::max_scroll() const {
    return std::max(0.0, content_len() - view_along());
}

std::pair<double, double> Layout::slot(std::size_t i) const {
    const double line = static_cast<double>(i / static_cast<std::size_t>(lanes));
    const double lane = static_cast<double>(i % static_cast<std::size_t>(lanes));
    return columns() ? std::pair(kPad + line * cell_w, kPad + lane * cell_h)
                     : std::pair(kPad + lane * cell_w, kPad + line * cell_h);
}

std::optional<std::size_t> Layout::index_at(double x, double y) const {
    const double cx = x - kPad;
    const double cy = y - kPad;
    if (cx < 0 || cy < 0 || cell_w <= 0 || cell_h <= 0) {
        return std::nullopt;
    }
    const auto col = static_cast<long long>(cx / cell_w);
    const auto row = static_cast<long long>(cy / cell_h);
    long long i;
    if (columns()) {
        if (row >= lanes) {
            return std::nullopt;
        }
        i = col * lanes + row;
    } else {
        if (col >= lanes) {
            return std::nullopt;
        }
        i = row * lanes + col;
    }
    return i < static_cast<long long>(count) ? std::optional(static_cast<std::size_t>(i)) : std::nullopt;
}

std::vector<std::size_t> Layout::box_hits(std::pair<double, double> a, std::pair<double, double> b) const {
    std::vector<std::size_t> hits;
    const double min_x = std::min(a.first, b.first) - kPad;
    const double max_x = std::max(a.first, b.first) - kPad;
    const double min_y = std::min(a.second, b.second) - kPad;
    const double max_y = std::max(a.second, b.second) - kPad;
    if (max_x < 0 || max_y < 0 || count == 0 || cell_w <= 0 || cell_h <= 0) {
        return hits;
    }
    // only the lines and lanes that exist: a box dragged far past the end must not walk millions of empty slots
    const long long lines = static_cast<long long>((count + static_cast<std::size_t>(lanes) - 1) /
                                                   static_cast<std::size_t>(lanes));
    const long long max_col = (columns() ? lines : lanes) - 1;
    const long long max_row = (columns() ? lanes : lines) - 1;
    const auto first_col = static_cast<long long>(std::floor(std::max(0.0, min_x) / cell_w));
    const auto first_row = static_cast<long long>(std::floor(std::max(0.0, min_y) / cell_h));
    const long long c2 = std::min(max_col, static_cast<long long>(std::floor(std::min(max_x, 1e15) / cell_w)));
    const long long r2 = std::min(max_row, static_cast<long long>(std::floor(std::min(max_y, 1e15) / cell_h)));
    for (long long r = first_row; r <= r2; ++r) {
        for (long long c = first_col; c <= c2; ++c) {
            const long long i = columns() ? c * lanes + r : r * lanes + c;
            if (i < static_cast<long long>(count)) {
                hits.push_back(static_cast<std::size_t>(i));
            }
        }
    }
    std::sort(hits.begin(), hits.end());
    return hits;
}

std::pair<long, long> Layout::visible(double offset) const {
    if (count == 0 || along() <= 0) {
        return {0, -1};
    }
    const double view = view_along();
    const long first_line = static_cast<long>(std::max(0.0, std::floor((offset - kPad) / along())));
    const long last_line = static_cast<long>(std::floor((offset + view - kPad) / along()));
    const long first = first_line * lanes;
    const long last = std::min(static_cast<long>(count) - 1, (last_line + 1) * lanes - 1);
    return {first, last};
}

double Layout::offset_to_show(std::size_t i, double offset) const {
    const double start = kPad + static_cast<double>(i / static_cast<std::size_t>(lanes)) * along();
    const double end = start + along();
    const double view = view_along();
    if (start - kPad < offset) {
        return std::max(0.0, start - kPad);
    }
    if (end + kPad > offset + view) {
        return std::min(max_scroll(), end + kPad - view);
    }
    return offset;
}

long Layout::target(Move key, long current) const {
    const long n = static_cast<long>(count);
    if (n == 0) {
        return -1;
    }
    const long across = lanes;
    const long along_step = columns() ? 1 : across;  // up / down in row flow jump a row
    const long side = columns() ? across : 1;
    const long page = std::max(1L, static_cast<long>(view_along() / along())) * across;
    long t = current;
    switch (key) {
        case Move::Left: t = current - side; break;
        case Move::Right: t = current + side; break;
        case Move::Up: t = current - along_step; break;
        case Move::Down: t = current + along_step; break;
        case Move::PageUp: t = current - page; break;
        case Move::PageDown: t = current + page; break;
        case Move::Home: t = 0; break;
        case Move::End: t = n - 1; break;
    }
    // past an edge: stop at the first or last item (Down from a full row to a shorter last row lands on the last one)
    return current < 0 ? 0 : std::max(0L, std::min(n - 1, t));
}

}  // namespace fileem::grid
