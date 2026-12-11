// Time-left estimates.
#include "core/eta.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <cmath>
#include <cstdint>

using fileem::Eta;

namespace {

constexpr std::int64_t S = 1'000'000'000;
constexpr std::int64_t MB = std::int64_t{1} << 20;

// One sample per second at `per_second` units, from second `from` to `to`; returns the last total.
std::int64_t feed(Eta& eta, std::int64_t done, std::int64_t per_second, int from, int to) {
    for (int t = from; t <= to; ++t) {
        eta.sample(t * S, done);
        done += per_second;
    }
    return done - per_second;
}

}  // namespace

TEST_CASE("noEstimateUntilItHasMeasuredForAWhile", "[eta]") {
    Eta eta;
    CHECK(eta.seconds_left(100 * MB) == -1);
    feed(eta, 0, 10 * MB, 0, 1);
    CHECK(eta.seconds_left(100 * MB) == -1);  // one second is too little to judge
    feed(eta, 20 * MB, 10 * MB, 2, 2);
    CHECK(eta.rate() > 0);
}

TEST_CASE("aSteadyRateGivesTheRemainingTime", "[eta]") {
    Eta eta;
    const auto done = feed(eta, 0, 10 * MB, 0, 4);  // 40 MB after 4 s
    CHECK(done == 40 * MB);
    CHECK(eta.rate() == Catch::Approx(10.0 * MB).margin(1));
    CHECK(eta.seconds_left(100 * MB) == 6);
}

TEST_CASE("theEstimateFollowsAChangeInSpeed", "[eta]") {
    Eta eta;
    auto done = feed(eta, 0, 100 * MB, 0, 10);  // fast at first (big files)
    done = feed(eta, done + MB, MB, 11, 30);    // then 1 MB/s (small files)
    // after a full window only the new speed counts
    CHECK(eta.rate() == Catch::Approx(1.0 * MB).margin(MB * 0.15));
    CHECK(std::abs(eta.seconds_left(done + 60 * MB) - 60) <= 10);
}

TEST_CASE("aResetForgetsThePauseSoWaitingDoesNotLookSlow", "[eta]") {
    Eta eta;
    const auto done = feed(eta, 0, 10 * MB, 0, 5);
    eta.reset();                              // paused from 5 s to 600 s
    CHECK(eta.seconds_left(200 * MB) == -1);  // measures afresh after resuming
    feed(eta, done + 10 * MB, 10 * MB, 600, 603);
    CHECK(eta.rate() == Catch::Approx(10.0 * MB).margin(1));  // the pause doesn't count as slow progress
}

TEST_CASE("noProgressMeansNoEstimateRatherThanInfinity", "[eta]") {
    Eta eta;
    feed(eta, 5 * MB, 0, 0, 5);
    CHECK(eta.seconds_left(100 * MB) == -1);
    CHECK(Eta::format(-1) == "");
}

TEST_CASE("timesAreRoundedToWhatPeopleExpect", "[eta]") {
    CHECK(Eta::format(0) == "Almost done");
    CHECK(Eta::format(4) == "Almost done");
    CHECK(Eta::format(7) == "About 10 seconds left");
    CHECK(Eta::format(45) == "About 45 seconds left");
    CHECK(Eta::format(58) == "About 1 minute left");
    CHECK(Eta::format(80) == "About 1 minute left");
    CHECK(Eta::format(100) == "About 2 minutes left");
    CHECK(Eta::format(59 * 60) == "About 59 minutes left");
    CHECK(Eta::format(3599) == "About 1 hour left");
    CHECK(Eta::format(3600) == "About 1 hour left");
    CHECK(Eta::format(3 * 3600 + 10) == "About 3 hours left");
    CHECK(Eta::format(2 * 3600 + 5 * 60) == "About 2 h 5 min left");
    CHECK(Eta::format(30 * 3600) == "More than a day left");
    CHECK(Eta::format(80 * 3600) == "More than 3 days left");
}
