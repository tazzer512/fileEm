#pragma once
// The file list's status line and type-ahead (ports of FileTab.updateStatus and typeAhead).

#include <chrono>
#include <cstdint>
#include <string>
#include <string_view>

namespace fileem::list_status {

struct Counts {
    std::size_t shown = 0;   // rows in the list
    std::size_t all = 0;     // rows read from the folder, hidden and filtered ones included
    bool filtering = false;  // the filter box has text
    std::size_t selected = 0;
    std::int64_t selected_bytes = 0;  // size of the selected files
    std::int64_t free = -1;           // free space of the folder's drive, -1 unknown
};

/// "12 items (3 hidden)     2 selected  ·  1.50 KB     52.3 GB free".
std::string text(const Counts& counts);

}  // namespace fileem::list_status

namespace fileem {

/// Typing a name's first letters finds it: letters typed within a second of each other are one
/// prefix; a space only continues a prefix that already started.
class TypeAhead {
public:
    using Clock = std::chrono::steady_clock;
    static constexpr std::chrono::milliseconds kTimeout{1000};

    /// Adds a typed character; returns the prefix to look for (empty: nothing to look for, e.g. a
    /// leading space).
    std::string type(std::string_view character, Clock::time_point now);
    /// Whether a typing is going on at `now` (the next space belongs to the name).
    bool active(Clock::time_point now) const { return !prefix_.empty() && now - last_ <= kTimeout; }
    const std::string& prefix() const { return prefix_; }
    void reset() { prefix_.clear(); }

private:
    std::string prefix_;
    Clock::time_point last_{};
};

}  // namespace fileem
