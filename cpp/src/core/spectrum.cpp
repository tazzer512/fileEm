#include "core/spectrum.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace fileem::spectrum {

Analyzer::Analyzer(int bands)
    : ring_(WINDOW, 0.0f),
      window_(WINDOW),
      twiddle_(WINDOW / 2),
      reversed_(WINDOW),
      work_(WINDOW),
      levels_(static_cast<std::size_t>(std::max(1, bands)), 0.0f),
      peaks_(levels_.size(), 0.0f),
      hold_(levels_.size(), 0.0) {
    const double two_pi = 2 * std::numbers::pi;
    for (std::size_t i = 0; i < WINDOW; ++i) {
        window_[i] = static_cast<float>(0.5 - 0.5 * std::cos(two_pi * static_cast<double>(i) / (WINDOW - 1)));
    }
    for (std::size_t k = 0; k < WINDOW / 2; ++k) {
        const double a = -two_pi * static_cast<double>(k) / WINDOW;
        twiddle_[k] = {static_cast<float>(std::cos(a)), static_cast<float>(std::sin(a))};
    }
    std::size_t bits = 0;
    while ((std::size_t{1} << bits) < WINDOW) {
        ++bits;
    }
    for (std::size_t i = 0; i < WINDOW; ++i) {
        std::size_t r = 0;
        for (std::size_t b = 0; b < bits; ++b) {
            r |= ((i >> b) & 1U) << (bits - 1 - b);
        }
        reversed_[i] = r;
    }
}

void Analyzer::lay_out(int rate) {
    rate_ = rate;
    const auto n = levels_.size();
    const double high = std::min(HIGH_HZ, rate / 2.0);
    const double low = std::min(LOW_HZ, high / 2);
    const double bin_hz = static_cast<double>(rate) / WINDOW;
    edges_.assign(n + 1, 0.0);
    bins_.assign(n, {0, 0});
    for (std::size_t b = 0; b <= n; ++b) {
        edges_[b] = low * std::pow(high / low, static_cast<double>(b) / static_cast<double>(n));
    }
    for (std::size_t b = 0; b < n; ++b) {
        auto first = static_cast<std::size_t>(std::ceil(edges_[b] / bin_hz));
        auto last = static_cast<std::size_t>(std::floor(edges_[b + 1] / bin_hz));
        if (last < first) {  // a band narrower than a bin: the bin nearest its middle
            first = last = static_cast<std::size_t>(std::lround(std::sqrt(edges_[b] * edges_[b + 1]) / bin_hz));
        }
        first = std::clamp<std::size_t>(first, 1, WINDOW / 2 - 1);
        last = std::clamp<std::size_t>(last, first, WINDOW / 2 - 1);
        bins_[b] = {first, last};
    }
}

void Analyzer::push(std::span<const float> interleaved, int channels, int rate) {
    if (channels < 1 || rate < 1) {
        return;
    }
    if (rate != rate_) {
        lay_out(rate);
    }
    const auto ch = static_cast<std::size_t>(channels);
    const std::size_t frames = interleaved.size() / ch;
    // only the newest WINDOW frames can matter
    const std::size_t skip = frames > WINDOW ? frames - WINDOW : 0;
    for (std::size_t f = skip; f < frames; ++f) {
        float sum = 0;
        for (std::size_t c = 0; c < ch; ++c) {
            sum += interleaved[f * ch + c];
        }
        float v = sum / static_cast<float>(ch);
        if (!std::isfinite(v)) {
            v = 0;
        }
        ring_[write_] = std::clamp(v, -1.0f, 1.0f);
        write_ = (write_ + 1) % WINDOW;
    }
    if (frames > skip) {
        quiet_ = false;
    }
}

void Analyzer::silence() {
    std::fill(ring_.begin(), ring_.end(), 0.0f);
    quiet_ = true;
}

void Analyzer::clear() {
    silence();
    std::fill(levels_.begin(), levels_.end(), 0.0f);
    std::fill(peaks_.begin(), peaks_.end(), 0.0f);
    std::fill(hold_.begin(), hold_.end(), 0.0);
}

void Analyzer::fft() {
    // the window, oldest frame first, in bit-reversed order; then iterative radix-2 butterflies
    for (std::size_t i = 0; i < WINDOW; ++i) {
        work_[reversed_[i]] = {ring_[(write_ + i) % WINDOW] * window_[i], 0.0f};
    }
    for (std::size_t len = 2; len <= WINDOW; len <<= 1) {
        const std::size_t half = len / 2;
        const std::size_t step = WINDOW / len;
        for (std::size_t start = 0; start < WINDOW; start += len) {
            for (std::size_t k = 0; k < half; ++k) {
                const std::complex<float> t = twiddle_[k * step] * work_[start + k + half];
                work_[start + k + half] = work_[start + k] - t;
                work_[start + k] += t;
            }
        }
    }
}

void Analyzer::update(double seconds) {
    seconds = std::clamp(seconds, 0.0, 1.0);
    const bool sound = !quiet_ && rate_ > 0;
    if (sound) {
        fft();
    }
    // a full-scale sine through the Hann window peaks at |X| = N / 4
    const float scale = 4.0f / static_cast<float>(WINDOW);
    for (std::size_t b = 0; b < levels_.size(); ++b) {
        float target = 0;
        if (sound) {
            float most = 0;
            for (std::size_t k = bins_[b].first; k <= bins_[b].second; ++k) {
                most = std::max(most, std::abs(work_[k]) * scale);
            }
            if (most > 0) {
                const double db = 20 * std::log10(static_cast<double>(most));
                target = static_cast<float>(std::clamp((db - FLOOR_DB) / -FLOOR_DB, 0.0, 1.0));
            }
        }
        float& level = levels_[b];
        level = target >= level ? target : std::max(target, level - static_cast<float>(FALL_PER_S * seconds));
        float& peak = peaks_[b];
        if (level >= peak) {
            peak = level;
            hold_[b] = PEAK_HOLD_S;
        } else if (hold_[b] > 0) {
            hold_[b] -= seconds;
        } else {
            peak = std::max(level, peak - static_cast<float>(PEAK_FALL_PER_S * seconds));
        }
    }
}

bool Analyzer::settled() const {
    return quiet_ && std::all_of(peaks_.begin(), peaks_.end(), [](float p) { return p <= 0; });
}

std::pair<double, double> Analyzer::band_range(int band) const {
    if (band < 0 || static_cast<std::size_t>(band) + 1 >= edges_.size()) {
        return {0, 0};
    }
    return {edges_[static_cast<std::size_t>(band)], edges_[static_cast<std::size_t>(band) + 1]};
}

}  // namespace fileem::spectrum
