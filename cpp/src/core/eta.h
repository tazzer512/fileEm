#pragma once
// Time-left estimate of a running job from samples of its progress. The rate is measured over a
// sliding window of the last 10 s, so it follows changes in speed without jumping around. Waits
// (pause, a question to the user) must not count as slow progress: call reset() when the job stops.

#include <cstdint>
#include <deque>
#include <string>
#include <utility>

namespace fileem {

class Eta {
public:
    static constexpr std::int64_t kWindowNanos = 10'000'000'000;
    /// No estimate before this much measuring: the first moments are dominated by startup and caches.
    static constexpr std::int64_t kMinMeasureNanos = 2'000'000'000;

    /// Forgets all samples; the next estimate needs a fresh kMinMeasureNanos of progress.
    void reset();
    /// Records that `done` units were finished at `now_nanos` (any monotonic clock).
    void sample(std::int64_t now_nanos, std::int64_t done);
    /// Units per second over the window, or -1 while unknown.
    double rate() const;
    /// Seconds until `total` is reached at the current rate, or -1 while unknown.
    std::int64_t seconds_left(std::int64_t total) const;

    /// "About 2 minutes left"; coarse on purpose. Empty for a negative number of seconds.
    static std::string format(std::int64_t seconds);

private:
    std::deque<std::pair<std::int64_t, std::int64_t>> samples_;  // {time in nanos, units done}, oldest first
    std::int64_t measuring_since_ = -1;
};

}  // namespace fileem
