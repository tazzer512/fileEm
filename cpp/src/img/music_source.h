#pragma once
// Music that fileEm renders itself, sample by sample (C++ only): tracker modules (img/tracker) and C64 SID tunes
// (img/sid). ui/module_player plays any of them. Toolkit-free; not thread-safe: one thread uses a source at a time.

#include <cstddef>

namespace fileem::music {

class Source {
public:
    virtual ~Source() = default;

    /// Renders up to `frames` stereo frames (left, right, ...: `out` holds 2 × frames floats) at `rate` Hz; returns
    /// how many it rendered, fewer at the end and 0 past it (a source without an end always renders them all).
    virtual std::size_t render(int rate, float* out, std::size_t frames) = 0;
    /// Moves to `seconds` from the start of the song; returns where it went. Only when can_seek().
    virtual double seek(double seconds) = 0;
    virtual bool can_seek() const = 0;
    /// Where the next rendered frame is, in seconds from the start of the song.
    virtual double position() const = 0;

    /// The songs in it (subtunes; at least 1) and which one plays (0-based).
    virtual int songs() const { return 1; }
    virtual int song() const { return 0; }
    /// Starts song `index` (0-based) from its start; false when there is no such song or it can't be started.
    virtual bool select_song(int /*index*/) { return false; }
};

}  // namespace fileem::music
