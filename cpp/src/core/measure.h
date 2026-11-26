#pragma once
// Total size and item counts of files and folders (the Properties window's background walk; port of
// fileem-core's fs::measure).

#include <cstdint>
#include <filesystem>
#include <functional>
#include <stop_token>
#include <vector>

namespace fileem {

struct Totals {
    std::uint64_t bytes = 0;
    std::uint64_t files = 0;
    std::uint64_t folders = 0;
    bool operator==(const Totals&) const = default;
};

namespace measure {

/// `report` gets the totals so far this often while the walk runs.
constexpr std::chrono::milliseconds kReportEvery{150};

/// Walks `paths` without following links (a link counts as a file of size 0; junctions are not
/// entered) and returns the totals. A single folder doesn't count itself; with several paths every
/// folder does. Unreadable and missing items are skipped. `stop` ends the walk early with what was
/// counted.
Totals totals(const std::vector<std::filesystem::path>& paths, std::stop_token stop,
              const std::function<void(const Totals&)>& report = nullptr);

}  // namespace measure
}  // namespace fileem
