#include "core/bookmarks.h"

#include <algorithm>
#include <system_error>

#include "core/fs_util.h"
#include "core/os.h"
#include "core/text.h"

namespace fileem {

namespace fs = std::filesystem;

namespace {

constexpr std::string_view kPrefix = "bookmarks.";

bool same_path(const fs::path& a, const fs::path& b) {
    return fs_util::is_same_or_inside(a, b) && fs_util::is_same_or_inside(b, a);
}

std::string clean_name(std::string_view name, const fs::path& path) {
    return text::is_blank(name) ? fs_util::display_name(path) : text::strip(name);
}

// Java's Path.of throws for these; entries like that in a session file are skipped.
bool valid_path_text(const std::string& s) {
    if (s.find('\0') != std::string::npos) {
        return false;
    }
    if (os::is_windows()) {
        for (std::size_t i = 0; i < s.size(); ++i) {
            const char c = s[i];
            if (static_cast<unsigned char>(c) < 0x20 || std::string_view("<>\"|?*").find(c) != std::string_view::npos ||
                (c == ':' && i != 1)) {
                return false;
            }
        }
    }
    return true;
}

}  // namespace

fs::path Bookmarks::normalize(const fs::path& p) {
    fs::path n = fs::absolute(p).lexically_normal();
    if (!n.has_filename() && n.has_relative_path()) {
        n = n.parent_path();  // "dir/" -> "dir"
    }
    return n;
}

Bookmarks::Bookmarks(Session& session) : session_(session) {
    load();
}

int Bookmarks::index_of(const fs::path& dir) const {
    const fs::path p = normalize(dir);
    for (std::size_t i = 0; i < items_.size(); ++i) {
        if (same_path(items_[i].path, p)) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

bool Bookmarks::contains(const fs::path& dir) const {
    return index_of(dir) >= 0;
}

std::optional<Bookmark> Bookmarks::find(const fs::path& dir) const {
    const int i = index_of(dir);
    if (i < 0) {
        return std::nullopt;
    }
    return items_[static_cast<std::size_t>(i)];
}

bool Bookmarks::add(const fs::path& dir) {
    return add(dir, fs_util::display_name(normalize(dir)));
}

bool Bookmarks::add(const fs::path& dir, std::string_view name) {
    const fs::path p = normalize(dir);
    if (contains(p)) {
        return false;
    }
    items_.push_back({clean_name(name, p), p});
    changed();
    return true;
}

void Bookmarks::remove(const fs::path& dir) {
    const int i = index_of(dir);
    if (i >= 0) {
        items_.erase(items_.begin() + i);
        changed();
    }
}

void Bookmarks::rename(const fs::path& dir, std::string_view name) {
    const int i = index_of(dir);
    if (i >= 0) {
        Bookmark& b = items_[static_cast<std::size_t>(i)];
        b.name = clean_name(name, b.path);
        changed();
    }
}

void Bookmarks::relocate(const fs::path& from, const fs::path& to) {
    const fs::path f = normalize(from);
    const fs::path t = normalize(to);
    bool any = false;
    for (Bookmark& b : items_) {
        if (!fs_util::is_same_or_inside(b.path, f)) {
            continue;
        }
        const fs::path relative = b.path.lexically_relative(f);
        const fs::path moved = relative.empty() || relative == "." ? t : normalize(t / relative);
        const bool renamed_folder = same_path(b.path, f) && b.name == fs_util::display_name(f);
        b = {renamed_folder ? fs_util::display_name(moved) : b.name, moved};
        any = true;
    }
    if (any) {
        changed();
    }
}

void Bookmarks::move(const fs::path& dir, int delta) {
    const int from = index_of(dir);
    if (from < 0) {
        return;
    }
    const int last = static_cast<int>(items_.size()) - 1;
    const int to = std::max(0, std::min(last, from + delta));
    if (to != from) {
        Bookmark moved = std::move(items_[static_cast<std::size_t>(from)]);
        items_.erase(items_.begin() + from);
        items_.insert(items_.begin() + to, std::move(moved));
        changed();
    }
}

void Bookmarks::load() {
    const int count = session_.get_int(std::string(kPrefix) + "count", 0);
    for (int i = 0; i < count; ++i) {
        const std::string base = std::string(kPrefix) + std::to_string(i);
        const auto path = session_.get(base + ".path");
        if (!path || text::is_blank(*path) || !valid_path_text(*path)) {
            continue;
        }
        const fs::path p = normalize(fs_util::from_utf8(*path));
        if (!contains(p)) {
            items_.push_back({clean_name(session_.get(base + ".name").value_or(""), p), p});
        }
    }
}

void Bookmarks::wait_for_save() {
    if (last_save_.valid()) {
        last_save_.wait();
    }
}

void Bookmarks::changed() {
    session_.remove_prefix(kPrefix);
    session_.put_int(std::string(kPrefix) + "count", static_cast<long long>(items_.size()));
    for (std::size_t i = 0; i < items_.size(); ++i) {
        const std::string base = std::string(kPrefix) + std::to_string(i);
        session_.put(base + ".name", items_[i].name);
        session_.put(base + ".path", fs_util::to_utf8(items_[i].path));
    }
    // on the session's writer thread, in order with the other background saves (a newer save always
    // wins); the session writes what is queued before it goes, and the window saves on close
    if (std::future<void> queued = session_.save_in_background(); queued.valid()) {
        last_save_ = std::move(queued);
    }
    for (const auto& listener : listeners_) {
        listener();
    }
}

}  // namespace fileem
