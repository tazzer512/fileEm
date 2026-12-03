#include "core/recent_files.h"

#include <algorithm>
#include <charconv>
#include <string>

#include "core/fs_util.h"

namespace fileem {

namespace {
constexpr std::string_view kFiles = "recent.files.";
constexpr std::string_view kTimes = "recent.times.";
constexpr std::string_view kHiddenKey = "recent.hidden.";
constexpr std::string_view kCleared = "recent.cleared";

std::int64_t to_int(std::string_view s) {
    std::int64_t v = 0;
    const auto r = std::from_chars(s.data(), s.data() + s.size(), v);
    return r.ec == std::errc() ? v : 0;
}
}  // namespace

RecentFiles::RecentFiles(Session& session) : session_(session) {
    for (std::size_t i = 0; i < kMax; ++i) {
        const auto p = session_.get(std::string(kFiles) + std::to_string(i));
        if (p && !p->empty()) {
            const std::filesystem::path path = fs_util::from_utf8(*p);
            const bool seen = std::any_of(items_.begin(), items_.end(), [&](const RecentEntry& e) { return e.path == path; });
            if (path.is_absolute() && !seen) {
                items_.push_back({path, to_int(session_.get(std::string(kTimes) + std::to_string(i)).value_or("0"))});
            }
        }
    }
    for (std::size_t i = 0; i < kHidden; ++i) {
        const auto p = session_.get(std::string(kHiddenKey) + std::to_string(i));
        if (!p) {
            break;
        }
        hidden_.push_back(fs_util::from_utf8(*p));
    }
    cleared_ = to_int(session_.get(std::string(kCleared)).value_or("0"));
}

std::vector<std::filesystem::path> RecentFiles::items() const {
    std::vector<std::filesystem::path> out;
    for (const RecentEntry& e : items_) {
        out.push_back(e.path);
    }
    return out;
}

void RecentFiles::add(const std::filesystem::path& file, std::int64_t time) {
    if (!file.is_absolute()) {
        return;
    }
    items_.erase(std::remove_if(items_.begin(), items_.end(), [&](const RecentEntry& e) { return e.path == file; }),
                 items_.end());
    items_.insert(items_.begin(), {file, time});
    if (items_.size() > kMax) {
        items_.resize(kMax);
    }
    hidden_.erase(std::remove(hidden_.begin(), hidden_.end(), file), hidden_.end());  // opened again: shown again
    save();
}

void RecentFiles::remove(const std::filesystem::path& file) {
    items_.erase(std::remove_if(items_.begin(), items_.end(), [&](const RecentEntry& e) { return e.path == file; }),
                 items_.end());
    if (std::find(hidden_.begin(), hidden_.end(), file) == hidden_.end()) {
        hidden_.insert(hidden_.begin(), file);
        if (hidden_.size() > kHidden) {
            hidden_.resize(kHidden);
        }
    }
    save();
}

void RecentFiles::clear(std::int64_t time) {
    items_.clear();
    hidden_.clear();  // the clear's time hides those already
    cleared_ = std::max(cleared_, time);
    save();
}

std::vector<std::filesystem::path> RecentFiles::merged(const std::vector<RecentEntry>& system) const {
    std::vector<RecentEntry> all = items_;  // fileEm's own first: they win a tie
    for (const RecentEntry& e : system) {
        if (e.time <= cleared_ || std::find(hidden_.begin(), hidden_.end(), e.path) != hidden_.end()) {
            continue;
        }
        const auto same = std::find_if(all.begin(), all.end(), [&](const RecentEntry& a) { return a.path == e.path; });
        if (same == all.end()) {
            all.push_back(e);
        } else {
            same->time = std::max(same->time, e.time);
        }
    }
    std::stable_sort(all.begin(), all.end(), [](const RecentEntry& a, const RecentEntry& b) { return a.time > b.time; });
    std::vector<std::filesystem::path> out;
    for (const RecentEntry& e : all) {
        if (out.size() == kShown) {
            break;
        }
        out.push_back(e.path);
    }
    return out;
}

void RecentFiles::save() {
    session_.remove_prefix(kFiles);
    session_.remove_prefix(kTimes);
    session_.remove_prefix(kHiddenKey);
    for (std::size_t i = 0; i < items_.size(); ++i) {
        session_.put(std::string(kFiles) + std::to_string(i), fs_util::to_utf8(items_[i].path));
        session_.put(std::string(kTimes) + std::to_string(i), std::to_string(items_[i].time));
    }
    for (std::size_t i = 0; i < hidden_.size(); ++i) {
        session_.put(std::string(kHiddenKey) + std::to_string(i), fs_util::to_utf8(hidden_[i]));
    }
    session_.put(std::string(kCleared), std::to_string(cleared_));
}

namespace recent {

namespace {

/// Days since 1970-01-01 of a proleptic Gregorian date (Howard Hinnant's days_from_civil).
std::int64_t days_from_civil(std::int64_t y, unsigned m, unsigned d) {
    y -= m <= 2 ? 1 : 0;
    const std::int64_t era = (y >= 0 ? y : y - 399) / 400;
    const auto yoe = static_cast<unsigned>(y - era * 400);
    const unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + static_cast<std::int64_t>(doe) - 719468;
}

bool number(std::string_view s, std::size_t at, std::size_t len, int& out) {
    if (at + len > s.size()) {
        return false;
    }
    const auto r = std::from_chars(s.data() + at, s.data() + at + len, out);
    return r.ec == std::errc() && r.ptr == s.data() + at + len;
}

/// An attribute's raw value in a tag's text, or empty.
std::string_view attribute(std::string_view tag, std::string_view name) {
    std::size_t from = 0;
    while (true) {
        const std::size_t at = tag.find(name, from);
        if (at == std::string_view::npos) {
            return {};
        }
        const std::size_t eq = at + name.size();
        const bool starts_word = at == 0 || tag[at - 1] == ' ' || tag[at - 1] == '\t' || tag[at - 1] == '\n' ||
                                 tag[at - 1] == '\r';
        if (starts_word && eq + 1 < tag.size() && tag[eq] == '=' && (tag[eq + 1] == '"' || tag[eq + 1] == '\'')) {
            const std::size_t close = tag.find(tag[eq + 1], eq + 2);
            return close == std::string_view::npos ? std::string_view() : tag.substr(eq + 2, close - eq - 2);
        }
        from = at + 1;
    }
}

int hex(char c) {
    return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
}

/// A file:// URL's local path (percent-decoded bytes; XML's &amp; and the like first), or empty.
std::filesystem::path local_path(std::string_view href) {
    std::string url;
    for (std::size_t i = 0; i < href.size(); ++i) {
        if (href[i] == '&') {
            const std::size_t semi = href.find(';', i);
            const std::string_view e = semi == std::string_view::npos ? std::string_view() : href.substr(i + 1, semi - i - 1);
            const char c = e == "amp" ? '&' : e == "apos" ? '\'' : e == "quot" ? '"' : e == "lt" ? '<' : e == "gt" ? '>' : 0;
            if (c != 0) {
                url += c;
                i = semi;
                continue;
            }
        }
        url += href[i];
    }
    constexpr std::string_view scheme = "file://";
    if (url.compare(0, scheme.size(), scheme) != 0) {
        return {};
    }
    std::string_view rest = std::string_view(url).substr(scheme.size());
    if (!rest.starts_with('/')) {  // file://host/path: another machine's, unless it is this one
        if (!rest.starts_with("localhost/")) {
            return {};
        }
        rest.remove_prefix(9);
    }
    std::string bytes;
    for (std::size_t i = 0; i < rest.size(); ++i) {
        if (rest[i] == '%' && i + 2 < rest.size() && hex(rest[i + 1]) >= 0 && hex(rest[i + 2]) >= 0) {
            bytes += static_cast<char>(hex(rest[i + 1]) * 16 + hex(rest[i + 2]));
            i += 2;
        } else {
            bytes += rest[i];
        }
    }
    if (bytes.find('\0') != std::string::npos) {
        return {};
    }
    return fs_util::from_utf8(bytes);
}

}  // namespace

std::int64_t parse_time(std::string_view s) {
    int y = 0, mo = 0, d = 0, h = 0, mi = 0, se = 0;
    if (!number(s, 0, 4, y) || s.size() < 19 || s[4] != '-' || !number(s, 5, 2, mo) || s[7] != '-' ||
        !number(s, 8, 2, d) || s[10] != 'T' || !number(s, 11, 2, h) || s[13] != ':' || !number(s, 14, 2, mi) ||
        s[16] != ':' || !number(s, 17, 2, se)) {
        return 0;
    }
    if (mo < 1 || mo > 12 || d < 1 || d > 31 || h > 23 || mi > 59 || se > 60) {
        return 0;
    }
    return days_from_civil(y, static_cast<unsigned>(mo), static_cast<unsigned>(d)) * 86400 + h * 3600 + mi * 60 + se;
}

std::vector<RecentEntry> parse_xbel(std::string_view xml) {
    std::vector<RecentEntry> out;
    std::size_t from = 0;
    while (true) {
        const std::size_t at = xml.find("<bookmark", from);
        if (at == std::string_view::npos) {
            break;
        }
        const std::size_t end = xml.find('>', at);
        if (end == std::string_view::npos) {
            break;
        }
        const std::string_view tag = xml.substr(at, end - at);
        from = end;
        if (tag.size() > 9 && tag[9] != ' ' && tag[9] != '\t' && tag[9] != '\n' && tag[9] != '\r') {
            continue;  // <bookmark:applications> and the like
        }
        const std::filesystem::path path = local_path(attribute(tag, "href"));
        if (path.empty() || !path.is_absolute()) {
            continue;
        }
        std::int64_t time = 0;
        for (const char* name : {"added", "modified", "visited"}) {
            time = std::max(time, parse_time(attribute(tag, name)));
        }
        out.push_back({path, time});
    }
    return out;
}

}  // namespace recent

}  // namespace fileem
