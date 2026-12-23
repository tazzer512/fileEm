#pragma once
// Music that fileEm renders itself, sample by sample: tracker modules (img/tracker) and C64 SID tunes
// (img/sid). ui/module_player plays any of them. Toolkit-free; not thread-safe: one thread uses a source at a time.

#include <cstddef>
#include <functional>
#include <span>

namespace fileem::music {

class Source {
public:
    virtual ~Source() = default;

    /// Renders up to `frames` stereo frames (left, right, ...: `out` holds 2 × frames floats) at `rate` Hz; returns
    /// how many it rendered, fewer at the end and 0 past it (a source without an end always renders them all).
    virtual std::size_t render(int rate, float* out, std::size_t frames) = 0;
    /// Moves to `seconds` from the start of the song; returns where it went. Only when can_seek(). `stop` is asked now and
    /// then by one that takes long to get there: true leaves it on the way.
    virtual double seek(double seconds, const std::function<bool()>& stop = {}) = 0;
    virtual bool can_seek() const = 0;
    /// Where the next rendered frame is, in seconds from the start of the song.
    virtual double position() const = 0;

    /// The songs in it (subtunes; at least 1) and which one plays (0-based).
    virtual int songs() const { return 1; }
    virtual int song() const { return 0; }
    /// Starts song `index` (0-based) from its start; false when there is no such song or it can't be started.
    virtual bool select_song(int /*index*/) { return false; }

    // ---- its channels apart (a module's tracks, the SID's voices), for the visualiser's waves ----
    /// One channel sample for this many rendered frames.
    static constexpr std::size_t CHANNEL_STEP = 4;
    /// The most channels given apart.
    static constexpr int MAX_CHANNELS = 16;
    /// Whether render() is to keep the channels too (it costs time: only while they are looked at); how many it gives, 0
    /// when it can't.
    virtual int want_channels(bool /*on*/) { return 0; }
    /// The channels of what render() rendered last: frames / CHANNEL_STEP times one sample of every channel.
    virtual std::span<const float> channel_samples() const { return {}; }
};

}  // namespace fileem::music
