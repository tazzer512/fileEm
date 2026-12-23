#pragma once
// The three voices of a SID chip apart, for the visualiser's waves: worked out from what a tune writes to the chip (pitch,
// wave form, pulse width, envelope), a few thousand times a second. A picture of the sound, not the sound: the chip
// itself (img/sid_chip) mixes its voices before anything can be taken from it. No Qt.

#include <array>
#include <cstdint>

namespace fileem::sid {

class Voices {
public:
    /// The tune wrote `value` to register `reg` (0..0x18).
    void write(unsigned reg, std::uint8_t value);
    /// `seconds` later (`clock`: the C64's cycles a second): each voice's level, -1..1.
    std::array<float, 3> advance(double seconds, double clock);
    void reset() { *this = Voices(); }

private:
    struct Voice {
        unsigned frequency = 0;  // of the phase, in 1/2^24 turns a cycle
        unsigned pulse = 0;      // 12 bits
        std::uint8_t control = 0;
        std::uint8_t attack_decay = 0;
        std::uint8_t sustain_release = 0;
        double phase = 0;        // 0..1
        double envelope = 0;     // 0..1
        bool attacking = false;
        std::uint32_t noise = 0x7ffff8;
        float noise_level = 0;
        int noise_step = 0;
    };
    std::array<Voice, 3> voices_;
};

}  // namespace fileem::sid
