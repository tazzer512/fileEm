#pragma once
// Tracker modules: ProTracker MOD, OctaMED MED, Scream Tracker S3M, Fasttracker XM, Impulse Tracker IT and
// the other formats libopenmpt reads, decoded to sound by libopenmpt (built with the app, cmake/Libopenmpt.cmake). A
// module is read from bytes (the preview's load job reads the file and parses it there, never on the UI thread) and
// then renders 32-bit float stereo at any rate. Toolkit-free; not thread-safe: one thread renders at a time.

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

#include "img/music_source.h"

namespace fileem::tracker {

/// The most of a module file that is read to play it; a bigger one is refused (the biggest real ones are a few MB).
inline constexpr std::size_t MAX_MODULE_BYTES = 64u * 1024 * 1024;

/// The extensions libopenmpt knows (lower case: "mod", "med", "xm" ...).
std::vector<std::string> supported_extensions();

/// What a module says about itself.
struct Facts {
    std::string title;
    std::string artist;
    std::string format;   ///< "ProTracker MOD", "OctaMED", "Impulse Tracker" ...
    std::string tracker;  ///< the program that saved it, when it says ("OctaMED Soundstudio")
    std::string date;     ///< when it was saved, when it says (ISO 8601 as libopenmpt gives it)
    long long duration_ms = 0;
    int channels = 0;  ///< the module's channels (tracks), not the speakers'
    int patterns = 0;
    int orders = 0;
    int instruments = 0;
    int samples = 0;
    int subsongs = 0;
};

class Module : public music::Source {
public:
    /// Reads a module from its bytes; null with `error` set when it isn't one libopenmpt can play.
    static std::unique_ptr<Module> load(std::span<const std::uint8_t> data, std::string& error);
    ~Module() override;
    Module(const Module&) = delete;
    Module& operator=(const Module&) = delete;

    const Facts& facts() const { return facts_; }

    /// Renders up to `frames` stereo frames (left, right, left, ...: `out` holds 2 × frames floats) at `rate` Hz;
    /// returns how many it rendered, fewer at the end (it plays once, without repeating) and 0 past it.
    std::size_t render(int rate, float* out, std::size_t frames) override;
    /// Moves to `seconds` from the start (clamped to the module); returns where it went.
    double seek(double seconds, const std::function<bool()>& stop = {}) override;
    bool can_seek() const override { return true; }
    /// Where the next rendered frame is, in seconds.
    double position() const override;
    int want_channels(bool on) override;
    std::span<const float> channel_samples() const override;

private:
    struct Impl;
    explicit Module(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> impl_;
    void follow(double seconds);
    Facts facts_;
};

}  // namespace fileem::tracker
