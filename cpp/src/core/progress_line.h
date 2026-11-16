#pragma once
// The progress row's detail line: "25%   ·   1.00 KB of 4.00 KB   ·   2.00 MB/s   ·   About 5 seconds left".

#include <cstdint>
#include <string>

namespace fileem {
class Eta;
}

namespace fileem::progress_line {

/// Percentage, amount (bytes or items) and, once known, `estimate` (speed and time left). A paused
/// operation says so instead of showing an estimate. Empty while `progress` is negative (unknown).
std::string detail_text(double progress, std::int64_t done, std::int64_t total, bool bytes, bool paused,
                        const std::string& estimate);

/// The estimate part: "2.00 MB/s   ·   About 5 seconds left", with whichever half is known.
std::string estimate_text(const Eta& eta, std::int64_t total, bool bytes);

}  // namespace fileem::progress_line
