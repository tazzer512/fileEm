#include "core/eta.h"

#include <algorithm>
#include <cmath>

namespace fileem {

void Eta::reset() {
    samples_.clear();
    measuring_since_ = -1;
}

void Eta::sample(std::int64_t now_nanos, std::int64_t done) {
    if (measuring_since_ < 0) {
        measuring_since_ = now_nanos;
    }
    samples_.emplace_back(now_nanos, done);
    // keep one sample at or beyond the window edge, so the window is always fully spanned
    while (samples_.size() > 2 && now_nanos - samples_[1].first >= kWindowNanos) {
        samples_.pop_front();
    }
}

double Eta::rate() const {
    if (samples_.size() < 2) {
        return -1;
    }
    const auto& first = samples_.front();
    const auto& last = samples_.back();
    const std::int64_t elapsed = last.first - first.first;
    if (last.first - measuring_since_ < kMinMeasureNanos || elapsed <= 0) {
        return -1;
    }
    return static_cast<double>(last.second - first.second) * 1e9 / static_cast<double>(elapsed);
}

std::int64_t Eta::seconds_left(std::int64_t total) const {
    const double r = rate();
    if (r <= 0 || samples_.empty()) {
        return -1;
    }
    const std::int64_t left = std::max<std::int64_t>(0, total - samples_.back().second);
    return static_cast<std::int64_t>(std::ceil(static_cast<double>(left) / r));
}

std::string Eta::format(std::int64_t seconds) {
    if (seconds < 0) {
        return "";
    }
    if (seconds < 5) {
        return "Almost done";
    }
    if (seconds < 60) {
        const std::int64_t s = (seconds + 4) / 5 * 5;  // up to the next 5 s
        return s >= 60 ? "About 1 minute left" : "About " + std::to_string(s) + " seconds left";
    }
    if (seconds < 3600) {
        const auto m = static_cast<std::int64_t>(std::llround(static_cast<double>(seconds) / 60.0));
        if (m >= 60) {
            return "About 1 hour left";
        }
        return m == 1 ? "About 1 minute left" : "About " + std::to_string(m) + " minutes left";
    }
    const auto total_minutes = static_cast<std::int64_t>(std::llround(static_cast<double>(seconds) / 60.0));
    const std::int64_t h = total_minutes / 60;
    const std::int64_t m = total_minutes % 60;
    if (h >= 24) {
        return "More than " + (h / 24 == 1 ? std::string("a day") : std::to_string(h / 24) + " days") + " left";
    }
    if (m == 0) {
        return h == 1 ? "About 1 hour left" : "About " + std::to_string(h) + " hours left";
    }
    return "About " + std::to_string(h) + " h " + std::to_string(m) + " min left";
}

}  // namespace fileem
