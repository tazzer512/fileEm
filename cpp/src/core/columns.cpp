#include "core/columns.h"

#include <algorithm>

namespace fileem::columns {

namespace {

using listing::SortKey;

const Info kInfos[kCount] = {
    {"name", "Name", 300, true, SortKey::Name},
    {"size", "Size", 95, true, SortKey::Size},
    {"type", "Type", 140, true, SortKey::Type},
    {"modified", "Date modified", 165, true, SortKey::Modified},
    {"created", "Date created", 165, false, SortKey::Created},
    {"accessed", "Date accessed", 165, false, std::nullopt},
    {"extension", "Extension", 80, false, SortKey::Extension},
    {"attributes", "Attributes", 160, false, std::nullopt},
};

std::string key_of(Column c, const char* what) {
    return std::string("columns.") + info(c).id + "." + what;
}

}  // namespace

const Info& info(Column c) {
    return kInfos[index(c)];
}

std::optional<Column> from_id(std::string_view id) {
    for (Column c : kAll) {
        if (id == info(c).id) {
            return c;
        }
    }
    return std::nullopt;
}

std::vector<int> fit(const std::vector<int>& preferred, int name_at, int available) {
    std::vector<int> out = preferred;
    long long excess = -static_cast<long long>(available);
    for (int w : preferred) {
        excess += w;
    }
    if (excess <= 0) {
        return out;
    }
    const auto n = static_cast<int>(out.size());
    if (name_at >= 0 && name_at < n) {
        const auto i = static_cast<std::size_t>(name_at);
        const long long give = std::min<long long>(excess, std::max(0, out[i] - kFitMinName));
        out[i] -= static_cast<int>(give);
        excess -= give;
    }
    // The others, in proportion to their slack above the minimum; the rounding's leftover pixels one at a time.
    long long slack = 0;
    for (int k = 0; k < n; ++k) {
        if (k != name_at) {
            slack += std::max(0, out[static_cast<std::size_t>(k)] - kFitMinOther);
        }
    }
    if (excess <= 0 || slack <= 0) {
        return out;
    }
    const long long take = std::min(excess, slack);
    long long taken = 0;
    for (int k = 0; k < n; ++k) {
        const auto i = static_cast<std::size_t>(k);
        if (k == name_at) {
            continue;
        }
        const long long cut = take * std::max(0, out[i] - kFitMinOther) / slack;
        out[i] -= static_cast<int>(cut);
        taken += cut;
    }
    for (int k = 0; k < n && taken < take; ++k) {
        const auto i = static_cast<std::size_t>(k);
        if (k != name_at && out[i] > kFitMinOther) {
            --out[i];
            ++taken;
        }
    }
    return out;
}

Layout::Layout() {
    for (Column c : kAll) {
        width[static_cast<std::size_t>(index(c))] = info(c).default_width;
        visible[static_cast<std::size_t>(index(c))] = info(c).default_visible;
        order.push_back(c);
    }
}

Layout Layout::restore(const Session& s) {
    Layout layout;
    if (const auto saved = s.get("columns.order")) {
        std::vector<Column> ordered;
        std::array<bool, kCount> used{};
        std::size_t start = 0;
        while (start <= saved->size()) {
            const auto comma = saved->find(',', start);
            const std::string id = saved->substr(start, comma == std::string::npos ? std::string::npos : comma - start);
            if (const auto c = from_id(id); c && !used[static_cast<std::size_t>(index(*c))]) {
                used[static_cast<std::size_t>(index(*c))] = true;
                ordered.push_back(*c);
            }
            if (comma == std::string::npos) {
                break;
            }
            start = comma + 1;
        }
        for (Column c : kAll) {  // columns the saved order doesn't know follow in their default order
            if (!used[static_cast<std::size_t>(index(c))]) {
                ordered.push_back(c);
            }
        }
        layout.order = std::move(ordered);
    }
    for (Column c : kAll) {
        const auto i = static_cast<std::size_t>(index(c));
        layout.width[i] = std::max(20, s.get_int(key_of(c, "width"), layout.width[i]));
        layout.visible[i] = s.get_bool(key_of(c, "visible"), layout.visible[i]);
    }
    if (layout.shown().empty()) {
        layout.visible[0] = true;  // a list without any column shows nothing
    }
    return layout;
}

void Layout::save(Session& s) const {
    std::string ids;
    for (Column c : order) {
        ids += (ids.empty() ? "" : ",");
        ids += info(c).id;
    }
    s.put("columns.order", ids);
    for (Column c : kAll) {
        const auto i = static_cast<std::size_t>(index(c));
        s.put_int(key_of(c, "width"), width[i]);
        s.put_bool(key_of(c, "visible"), visible[i]);
    }
}

std::vector<Column> Layout::shown() const {
    std::vector<Column> out;
    for (Column c : order) {
        if (visible[static_cast<std::size_t>(index(c))]) {
            out.push_back(c);
        }
    }
    return out;
}

Sort Sort::restore(const Session& s) {
    Sort sort;
    const std::string id = s.get("sort.column", "name");
    sort.column = from_id(id);
    if (sort.column && !info(*sort.column).sort) {
        sort.column = std::nullopt;  // a column the list can't be ordered by
    }
    sort.ascending = s.get_bool("sort.ascending", true);
    return sort;
}

void Sort::save(Session& s) const {
    if (!column) {
        s.put("sort.column", "");
        return;
    }
    s.put("sort.column", info(*column).id);
    s.put_bool("sort.ascending", ascending);
}

listing::SortKey Sort::key() const {
    return column ? *info(*column).sort : SortKey::Name;
}

}  // namespace fileem::columns
