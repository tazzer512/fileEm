// The music visualiser's analysis (core/spectrum, C++ only).
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <vector>

#include "core/spectrum.h"

using namespace fileem;
using spectrum::Analyzer;

namespace {

/// `frames` frames of a sine at `hz` with `amplitude`, the same in each of `channels`.
std::vector<float> sine(double hz, int rate, std::size_t frames, int channels = 1, double amplitude = 1.0) {
    std::vector<float> out;
    out.reserve(frames * static_cast<std::size_t>(channels));
    for (std::size_t f = 0; f < frames; ++f) {
        const auto v = static_cast<float>(amplitude * std::sin(2 * std::numbers::pi * hz * static_cast<double>(f) / rate));
        out.insert(out.end(), static_cast<std::size_t>(channels), v);
    }
    return out;
}

/// The band that holds `hz`.
int band_of(const Analyzer& a, double hz) {
    for (int b = 0; b < a.bands(); ++b) {
        const auto [low, high] = a.band_range(b);
        if (hz >= low && hz < high) {
            return b;
        }
    }
    return -1;
}

int loudest(const Analyzer& a) {
    const auto& l = a.levels();
    return static_cast<int>(std::max_element(l.begin(), l.end()) - l.begin());
}

}  // namespace

TEST_CASE("the bands are spaced on a log scale from 40 Hz to 16 kHz, capped at half the rate", "[spectrum]") {
    Analyzer a(32);
    CHECK(a.rate() == 0);
    CHECK(a.bands() == 32);
    a.push(sine(1000, 44100, 64), 1, 44100);
    CHECK(a.rate() == 44100);
    CHECK(std::abs(a.band_range(0).first - 40) < 1e-9);
    CHECK(std::abs(a.band_range(31).second - 16000) < 1e-6);
    for (int b = 0; b < 32; ++b) {
        const auto [low, high] = a.band_range(b);
        CHECK(high > low);
        if (b > 0) {
            CHECK(std::abs(low - a.band_range(b - 1).second) < 1e-9);  // no gaps
            // the same ratio from band to band
            CHECK(std::abs(high / low - a.band_range(b - 1).second / a.band_range(b - 1).first) < 1e-9);
        }
    }
    CHECK(a.band_range(-1) == std::pair<double, double>{0, 0});
    CHECK(a.band_range(32) == std::pair<double, double>{0, 0});
    // a low rate: the top band ends at half of it
    a.push(sine(1000, 8000, 64), 1, 8000);
    CHECK(std::abs(a.band_range(31).second - 4000) < 1e-6);
}

TEST_CASE("a sine lights up its own band, a full-scale one to the top", "[spectrum]") {
    for (const double hz : {100.0, 1000.0, 5000.0, 12000.0}) {
        INFO(hz);
        Analyzer a(32);
        a.push(sine(hz, 44100, spectrum::WINDOW), 1, 44100);
        a.update(0.03);
        const int band = band_of(a, hz);
        REQUIRE(band >= 0);
        // low bands are narrower than an FFT bin (21.5 Hz): the nearest bin may sit in the next band
        CHECK(std::abs(loudest(a) - band) <= (hz < 200 ? 1 : 0));
        CHECK(a.levels()[static_cast<std::size_t>(loudest(a))] > 0.95f);
        // bands more than four bins away stay low (the Hann window's leakage is well under the floor)
        const double bin_hz = 44100.0 / spectrum::WINDOW;
        for (int b = 0; b < a.bands(); ++b) {
            const auto [low, high] = a.band_range(b);
            if (high < hz - 4 * bin_hz || low > hz + 4 * bin_hz) {
                CHECK(a.levels()[static_cast<std::size_t>(b)] < 0.35f);
            }
        }
    }
}

TEST_CASE("a quieter sine stands lower: the bars are on a 60 dB scale", "[spectrum]") {
    Analyzer a(32);
    a.push(sine(1000, 48000, spectrum::WINDOW, 1, 0.1), 1, 48000);  // -20 dB
    a.update(0.03);
    const float level = a.levels()[static_cast<std::size_t>(band_of(a, 1000))];
    CHECK(level > 0.6f);
    CHECK(level < 0.72f);
}

TEST_CASE("channels are mixed: stereo is as loud as mono, opposite channels cancel", "[spectrum]") {
    Analyzer mono(32);
    Analyzer stereo(32);
    mono.push(sine(2000, 44100, spectrum::WINDOW), 1, 44100);
    stereo.push(sine(2000, 44100, spectrum::WINDOW, 2), 2, 44100);
    mono.update(0.03);
    stereo.update(0.03);
    CHECK(std::abs(mono.levels()[20] - stereo.levels()[20]) < 1e-4f);
    CHECK(mono.levels() == stereo.levels());

    Analyzer cancelled(32);
    std::vector<float> opposite = sine(2000, 44100, spectrum::WINDOW, 2);
    for (std::size_t i = 1; i < opposite.size(); i += 2) {
        opposite[i] = -opposite[i];
    }
    cancelled.push(opposite, 2, 44100);
    cancelled.update(0.03);
    CHECK(*std::max_element(cancelled.levels().begin(), cancelled.levels().end()) == 0.0f);
}

TEST_CASE("only the newest window counts: a long buffer of one tone then another shows the last", "[spectrum]") {
    Analyzer a(32);
    std::vector<float> both = sine(200, 44100, 3 * spectrum::WINDOW);
    const std::vector<float> high = sine(8000, 44100, spectrum::WINDOW);
    both.insert(both.end(), high.begin(), high.end());
    a.push(both, 1, 44100);
    a.update(0.03);
    CHECK(loudest(a) == band_of(a, 8000));
    CHECK(a.levels()[static_cast<std::size_t>(band_of(a, 200))] < 0.35f);
}

TEST_CASE("silence: the bars fall back in their own time, the caps hold first, then all is settled", "[spectrum]") {
    Analyzer a(32);
    CHECK(a.settled());  // nothing yet
    a.update(0.1);
    CHECK(a.settled());
    a.push(sine(1000, 44100, spectrum::WINDOW), 1, 44100);
    CHECK_FALSE(a.settled());
    a.update(0.03);
    const auto band = static_cast<std::size_t>(band_of(a, 1000));
    const float top = a.levels()[band];
    REQUIRE(top > 0.95f);
    CHECK(a.peaks()[band] == top);

    a.silence();
    a.update(0.2);  // the bar falls FALL_PER_S a second; the cap holds
    CHECK(std::abs(a.levels()[band] - (top - static_cast<float>(spectrum::FALL_PER_S * 0.2))) < 1e-4f);
    CHECK(a.peaks()[band] == top);
    CHECK_FALSE(a.settled());
    a.update(0.2);
    a.update(0.2);  // the hold is over (0.6 s)
    CHECK(a.peaks()[band] == top);
    a.update(0.1);
    CHECK(a.peaks()[band] < top);
    CHECK(a.peaks()[band] >= a.levels()[band]);
    for (int i = 0; i < 20 && !a.settled(); ++i) {
        a.update(0.2);
    }
    CHECK(a.settled());
    CHECK(*std::max_element(a.levels().begin(), a.levels().end()) == 0.0f);
    CHECK(*std::max_element(a.peaks().begin(), a.peaks().end()) == 0.0f);
}

TEST_CASE("clear puts everything down at once; bad input is ignored", "[spectrum]") {
    Analyzer a(16);
    a.push(sine(1000, 44100, spectrum::WINDOW), 1, 44100);
    a.update(0.03);
    REQUIRE_FALSE(a.settled());
    a.clear();
    CHECK(a.settled());
    CHECK(*std::max_element(a.levels().begin(), a.levels().end()) == 0.0f);

    a.push(sine(1000, 44100, 64), 0, 44100);  // no channels
    a.push(sine(1000, 44100, 64), 1, 0);      // no rate
    CHECK(a.settled());
    // not-a-number and out-of-range samples never poison the bars
    std::vector<float> bad(spectrum::WINDOW, std::nanf(""));
    bad[5] = 1e30f;
    a.push(bad, 1, 44100);
    a.update(0.03);
    for (const float l : a.levels()) {
        CHECK(std::isfinite(l));
        CHECK(l >= 0.0f);
        CHECK(l <= 1.0f);
    }
    Analyzer none(0);  // at least one band
    CHECK(none.bands() == 1);
}
