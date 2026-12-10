#pragma once
// Commodore 64 SID tunes (C++ only): PSID and RSID files, emulated by libsidplayfp with reSIDfp (built with the app,
// cmake/Libsidplayfp.cmake). A tune is read from bytes (the preview's load job reads the file and parses it there) and
// then renders 32-bit float stereo (the C64 is mono: both sides the same). SID tunes have no end of their own: a tune
// plays until it is stopped, so there is no length and no seeking; a file holds one or more songs (subtunes). No C64
// ROMs are used: PSID tunes play on libsidplayfp's own driver. Toolkit-free; one thread uses a tune at a time.

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>

#include "img/music_source.h"

namespace fileem::sid {

/// The most of a SID file that is read to play it; a bigger one is refused (the C64 has 64 KB).
inline constexpr std::size_t MAX_SID_BYTES = 128u * 1024;

/// What a tune says about itself.
struct Facts {
    std::string title;
    std::string author;
    std::string released;  ///< "1986 Thalamus": the year and who put it out
    std::string format;    ///< "PSID", "RSID" ...
    std::string chip;      ///< "MOS 6581", "MOS 8580", "MOS 6581 / 8580", or "" when the file doesn't say
    std::string clock;     ///< "PAL", "NTSC", "PAL / NTSC", or ""
    int songs = 1;
    int start_song = 0;  ///< 0-based
    int chips = 1;       ///< SID chips it plays on (2 and 3 for stereo tunes)
};

class Tune : public music::Source {
public:
    /// Reads a tune from its bytes and starts its start song; null with `error` set when it isn't one that plays.
    static std::unique_ptr<Tune> load(std::span<const std::uint8_t> data, std::string& error);
    ~Tune() override;
    Tune(const Tune&) = delete;
    Tune& operator=(const Tune&) = delete;

    const Facts& facts() const { return facts_; }

    /// Renders `frames` frames (always all of them: a tune has no end; 0 when the emulation stopped).
    std::size_t render(int rate, float* out, std::size_t frames) override;
    double seek(double) override { return position(); }
    bool can_seek() const override { return false; }
    double position() const override;
    int songs() const override { return facts_.songs; }
    int song() const override { return song_; }
    bool select_song(int index) override;

private:
    struct Impl;
    explicit Tune(std::unique_ptr<Impl> impl);
    bool start(int index, int rate);
    std::unique_ptr<Impl> impl_;
    Facts facts_;
    int song_ = 0;
    int rate_ = 0;
    unsigned long long rendered_ = 0;  // frames since the song started
};

}  // namespace fileem::sid
