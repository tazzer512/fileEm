#pragma once
// The preview's music visualiser (C++ only): an equaliser-style spectrum of what plays. The samples the player hands
// over are mixed to mono into a window of the newest WINDOW frames; update() analyses that window (Hann window, FFT)
// into bands spaced evenly on a log scale and moves the bars on: a bar jumps up at once and falls back slowly, and a
// peak cap holds a moment above it before it falls too. No Qt, no allocation per update.

#include <complex>
#include <cstddef>
#include <span>
#include <utility>
#include <vector>

namespace fileem::spectrum {

/// The frames one analysis looks at (a power of two: 2048 frames are 46 ms at 44.1 kHz).
inline constexpr std::size_t WINDOW = 2048;
/// The lowest and highest frequencies the bands cover (Hz); the highest is capped at half the sample rate.
inline constexpr double LOW_HZ = 40;
inline constexpr double HIGH_HZ = 16000;
/// A bar's range: FLOOR_DB (empty) to 0 dB (full: a full-scale sine).
inline constexpr double FLOOR_DB = -60;
/// How fast a bar falls (its full height per second), how long a peak cap holds and how fast it falls then.
inline constexpr double FALL_PER_S = 1.5;
inline constexpr double PEAK_HOLD_S = 0.6;
inline constexpr double PEAK_FALL_PER_S = 0.8;

class Analyzer {
public:
    explicit Analyzer(int bands = 32);

    /// Adds samples: `interleaved` holds frames of `channels` values from -1 to 1, at `rate` frames a second. Only the
    /// newest WINDOW frames are kept. A new rate moves the bands' bins.
    void push(std::span<const float> interleaved, int channels, int rate);
    /// The window falls silent (paused, stopped): the bars fall back from where they are.
    void silence();
    /// Everything back to zero at once (another file).
    void clear();
    /// Analyses the window and moves the bars and caps on by `seconds`.
    void update(double seconds);

    int bands() const { return static_cast<int>(levels_.size()); }
    /// The bars' heights (0 to 1), lowest band first.
    const std::vector<float>& levels() const { return levels_; }
    /// The peak caps' heights (0 to 1), never below their bar.
    const std::vector<float>& peaks() const { return peaks_; }
    /// Every bar and cap is down: nothing moves until new samples come.
    bool settled() const;
    /// The sample rate the bands are laid out for (0 before the first samples).
    int rate() const { return rate_; }
    /// The band's lower and upper edge (Hz) at the current rate.
    std::pair<double, double> band_range(int band) const;

private:
    void lay_out(int rate);
    void fft();

    std::vector<float> ring_;  // the newest WINDOW frames, mono; write_ is where the next one goes
    std::size_t write_ = 0;
    bool quiet_ = true;  // nothing but zeros in the window (no FFT needed)
    int rate_ = 0;
    std::vector<float> window_;                 // the Hann window
    std::vector<std::complex<float>> twiddle_;  // e^(-2πik/N), k < N/2
    std::vector<std::size_t> reversed_;         // bit-reversed indices
    std::vector<std::complex<float>> work_;
    std::vector<std::pair<std::size_t, std::size_t>> bins_;  // each band's first and last FFT bin
    std::vector<double> edges_;                              // bands + 1 edges (Hz)
    std::vector<float> levels_;
    std::vector<float> peaks_;
    std::vector<double> hold_;  // seconds each cap still holds
};

}  // namespace fileem::spectrum
