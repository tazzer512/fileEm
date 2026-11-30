#pragma once
// Ordered, named folder bookmarks shared by both sides (port of Bookmarks). Every change is
// written to the session file at once, in the background (never a file write on the UI thread),
// so bookmarks survive a crash. Used from the UI thread.

#include <filesystem>
#include <functional>
#include <future>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "core/session.h"

namespace fileem {

struct Bookmark {
    std::string name;
    std::filesystem::path path;

    bool operator==(const Bookmark&) const = default;
};

class Bookmarks {
public:
    explicit Bookmarks(Session& session);

    /// The list in display order; read-only from outside.
    const std::vector<Bookmark>& items() const { return items_; }
    /// Called after every change of the list (the trees mirror it).
    void add_listener(std::function<void()> listener) { listeners_.push_back(std::move(listener)); }

    bool contains(const std::filesystem::path& dir) const;
    std::optional<Bookmark> find(const std::filesystem::path& dir) const;

    /// Adds `dir` named after the folder. False when it is already bookmarked.
    bool add(const std::filesystem::path& dir);
    bool add(const std::filesystem::path& dir, std::string_view name);
    void remove(const std::filesystem::path& dir);
    /// Renames a bookmark; a blank name falls back to the folder name.
    void rename(const std::filesystem::path& dir, std::string_view name);
    /// After a folder was renamed or moved: bookmarks of it, or of folders inside it, follow along
    /// (a name that is still the folder's own name follows too; custom names stay).
    void relocate(const std::filesystem::path& from, const std::filesystem::path& to);
    /// Moves a bookmark `delta` places up (negative) or down; clamped to the list.
    void move(const std::filesystem::path& dir, int delta);

    /// Waits until the last change is written (tests).
    void wait_for_save();

    /// Absolute and without "." / ".." parts or a trailing separator.
    static std::filesystem::path normalize(const std::filesystem::path& p);

private:
    int index_of(const std::filesystem::path& dir) const;
    void changed();
    void load();

    Session& session_;
    std::vector<Bookmark> items_;
    std::vector<std::function<void()>> listeners_;
    std::future<void> last_save_;
};

}  // namespace fileem
