#include "core/progress_line.h"

#include <cmath>

#include "core/eta.h"
#include "core/formats.h"

namespace fileem::progress_line {

std::string detail_text(double progress, std::int64_t done, std::int64_t total, bool bytes, bool paused,
                        const std::string& estimate) {
    if (progress < 0) {
        return "";
    }
    const std::string amount = bytes ? formats::size(done) + " of " + formats::size(total)
                                     : formats::count(done) + " of " + formats::count(total) + " items";
    // percent rounded half up, like Java's %.0f
    const auto percent = static_cast<long long>(std::floor(progress * 100 + 0.5));
    const std::string text = std::to_string(percent) + "%   ·   " + amount;
    if (paused) {
        return "Paused   ·   " + text;
    }
    return estimate.empty() ? text : text + "   ·   " + estimate;
}

std::string estimate_text(const Eta& eta, std::int64_t total, bool bytes) {
    const double rate = eta.rate();
    const std::string left = Eta::format(eta.seconds_left(total));
    const std::string speed = bytes && rate > 0 ? formats::size(static_cast<std::int64_t>(rate)) + "/s" : "";
    return speed.empty() || left.empty() ? left : speed + "   ·   " + left;
}

}  // namespace fileem::progress_line
