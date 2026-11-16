#include "core/file_search.h"

#include <algorithm>
#include <stdexcept>
#include <system_error>

#include "core/fs_util.h"
#include "core/text.h"

namespace fileem::file_search {

namespace {

std::vector<char32_t> folded(std::string_view s) {
    auto cps = text::decode(s);
    for (auto& c : cps) {
        c = text::fold(c);
    }
    return cps;
}

/// `*` any run, `?` one character; the whole name has to match.
bool glob(const std::vector<char32_t>& p, const std::vector<char32_t>& s) {
    std::size_t pi = 0;
    std::size_t si = 0;
    std::size_t star = std::string::npos;
    std::size_t mark = 0;
    while (si < s.size()) {
        if (pi < p.size() && (p[pi] == U'?' || (p[pi] != U'*' && p[pi] == s[si]))) {
            ++pi;
            ++si;
        } else if (pi < p.size() && p[pi] == U'*') {
            star = pi++;
            mark = si;
        } else if (star != std::string::npos) {
            pi = star + 1;
            si = ++mark;
        } else {
            return false;
        }
    }
    while (pi < p.size() && p[pi] == U'*') {
        ++pi;
    }
    return pi == p.size();
}

bool any(const std::vector<std::vector<char32_t>>& patterns, const std::vector<char32_t>& name) {
    return std::any_of(patterns.begin(), patterns.end(), [&](const auto& p) { return glob(p, name); });
}

}  // namespace

bool Matcher::operator()(std::string_view name) const {
    const auto n = folded(name);
    return (include_.empty() || any(include_, n)) && !any(exclude_, n);
}

std::vector<std::string> terms(std::string_view pattern) {
    std::vector<std::string> out;
    std::string cur;
    bool quoted = false;
    std::size_t pos = 0;
    while (pos < pattern.size()) {
        const std::size_t at = pos;
        const char32_t c = text::next(pattern, pos);
        if (c == U'"') {
            quoted = !quoted;
        } else if (!quoted && (text::is_space(c) || c == U';')) {
            if (!cur.empty()) {
                out.push_back(std::move(cur));
                cur.clear();
            }
        } else {
            cur.append(pattern.substr(at, pos - at));
        }
    }
    if (!cur.empty()) {
        out.push_back(std::move(cur));
    }
    return out;
}

std::optional<Matcher> matcher(std::string_view pattern) {
    Matcher m;
    for (const auto& term : terms(pattern)) {
        const bool not_ = !term.empty() && term[0] == '!';
        std::string g = not_ ? term.substr(1) : term;
        if (g.empty()) {
            continue;
        }
        if (g.find('*') == std::string::npos && g.find('?') == std::string::npos) {
            g = "*" + g + "*";
        }
        (not_ ? m.exclude_ : m.include_).push_back(folded(g));
    }
    if (m.include_.empty() && m.exclude_.empty()) {
        return std::nullopt;
    }
    return m;
}

bool search(const std::filesystem::path& root, const Matcher& match, bool include_hidden, Listener& listener,
            const std::stop_token& stop) {
    namespace fs = std::filesystem;
    std::error_code ec;
    if (!fs::is_directory(root, ec)) {
        throw std::runtime_error("Not a folder: " + fs_util::to_utf8(root));
    }
    // a linked folder is searched through its target, but results keep the path that was asked for
    fs::path start = root;
    if (fs::is_symlink(root, ec)) {
        start = fs::canonical(root, ec);
        if (ec) {
            throw std::runtime_error("Not a folder: " + fs_util::to_utf8(root));
        }
    }
    const auto shown = [&](const fs::path& p) {
        return start == root ? p : (p == start ? root : root / p.lexically_relative(start));
    };
    const auto more = [&] { return !stop.stop_requested() && listener.wants_more(); };

    std::vector<fs::path> pending = {start};
    while (!pending.empty()) {
        const fs::path dir = std::move(pending.back());
        pending.pop_back();
        if (!more()) {
            return false;
        }
        listener.entering(shown(dir));
        std::error_code open_error;
        fs::directory_iterator it(dir, fs::directory_options::none, open_error);
        if (open_error) {
            listener.failed(shown(dir));
            continue;
        }
        std::vector<fs::path> subfolders;
        for (; it != fs::directory_iterator(); it.increment(open_error)) {
            if (open_error) {
                break;
            }
            if (!more()) {
                return false;
            }
            const fs::path path = it->path();
            if (!include_hidden && fs_util::is_hidden(path)) {
                continue;
            }
            // the entry's own type: links are reported, never followed
            std::error_code type_error;
            const bool folder =
                it->is_directory(type_error) && !it->is_symlink(type_error) && !fs_util::is_junction(path);
            if (match(fs_util::to_utf8(path.filename()))) {
                listener.found(FileEntry::read(shown(path)));
            }
            if (folder) {
                subfolders.push_back(path);
            }
        }
        if (open_error) {
            listener.failed(shown(dir));  // a listing that broke off halfway
        }
        std::sort(subfolders.begin(), subfolders.end());
        pending.insert(pending.end(), subfolders.rbegin(), subfolders.rend());
    }
    return !stop.stop_requested();
}

}  // namespace fileem::file_search
