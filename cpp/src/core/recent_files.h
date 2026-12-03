#pragma once
// Recent files for the tree's Recent files section (C++ only): the files opened from fileEm (newest first, the last
// kMax, with when) merged with the desktop's own list (Linux: recently-used.xbel, read by platform/recent_system).
// Each change goes into the session (`recent.files.<i>` and `.time.<i>`, `recent.hidden.<i>`, `recent.cleared`);
// Autosave writes it. Removing or clearing never touches the desktop's list: fileEm remembers what it hides.

#include <cstdint>
#include <filesystem>
#include <string_view>
#include <vector>

#include "core/session.h"

namespace fileem {

struct RecentEntry {
    std::filesystem::path path;
    std::int64_t time = 0;  // seconds since 1970 (UTC); 0: unknown
    bool operator==(const RecentEntry&) const = default;
};

class RecentFiles {
public:
    static constexpr std::size_t kMax = 10;     // files opened from fileEm that are kept
    static constexpr std::size_t kShown = 15;   // entries the section shows
    static constexpr std::size_t kHidden = 200; // removed desktop entries remembered

    explicit RecentFiles(Session& session);

    /// The files opened from fileEm, newest first.
    std::vector<std::filesystem::path> items() const;
    /// Puts `file` first (moving it up when it is in the list), opened at `time`. Relative paths are ignored.
    void add(const std::filesystem::path& file, std::int64_t time);
    /// Takes `file` out, also when it comes from the desktop's list (remembered as hidden).
    void remove(const std::filesystem::path& file);
    /// Empties the section: fileEm's own list, and the desktop's entries up to `time`.
    void clear(std::int64_t time);

    /// What the section shows: fileEm's files and the desktop's (`system`, newer than the last clear and not hidden),
    /// newest first, each file once, at most kShown.
    std::vector<std::filesystem::path> merged(const std::vector<RecentEntry>& system) const;

private:
    void save();

    Session& session_;
    std::vector<RecentEntry> items_;
    std::vector<std::filesystem::path> hidden_;
    std::int64_t cleared_ = 0;
};

namespace recent {
/// The local files of a desktop bookmark file (freedesktop's recently-used.xbel): each bookmark's file:// href with
/// its newest time (modified, visited or added). Other schemes and hosts are left out; damaged input gives what was
/// read up to there.
std::vector<RecentEntry> parse_xbel(std::string_view xml);
/// An ISO 8601 UTC time ("2026-12-02T15:04:05.123Z") as seconds since 1970, 0 when it can't be read.
std::int64_t parse_time(std::string_view iso);
}  // namespace recent

}  // namespace fileem
