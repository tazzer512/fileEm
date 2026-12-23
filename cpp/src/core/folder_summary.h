#pragma once
// What the preview says about a folder: how many files and folders are in it, how big they are together, and its largest
// files. Links are never followed.
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <stop_token>
#include <string>
#include <vector>

#include "core/measure.h"

namespace fileem::folder_summary {

inline constexpr std::size_t LARGEST = 8;

struct Limits {
    std::uint64_t items = 1'000'000;
    std::chrono::milliseconds time{30'000};
};

struct LargeFile {
    std::filesystem::path path;  // from the folder on
    std::uint64_t bytes = 0;
    bool operator==(const LargeFile&) const = default;
};

struct Summary {
    std::uint64_t direct_files = 0;    // in the folder itself...
    std::uint64_t direct_folders = 0;
    Totals all;                        // ...and with everything in its folders
    std::vector<LargeFile> largest;    // the biggest first
    std::uint64_t unreadable = 0;      // folders that can't be opened
    bool counting = false;             // a report on the way: more to come
    bool cut = false;                  // it stopped at the limits
};

/// Walks the folder. `report` gets what was counted so far, a few times a second. Throws when the folder itself can't be
/// read; `stop` ends it with what was counted.
Summary summarise(const std::filesystem::path& folder, const std::stop_token& stop,
                  const std::function<void(const Summary&)>& report = nullptr, const Limits& limits = {});

/// The lines the preview shows: the name, "Folder", the counts and size, the largest files.
std::string to_text(const std::string& name, const Summary& s);

}  // namespace fileem::folder_summary
