#include "img/sid_voices.h"

#include <algorithm>
#include <cmath>

namespace fileem::sid {

namespace {

/// How long the envelope rises from nothing to full, by the 4-bit setting; falling takes three times as long.
constexpr std::array<double, 16> kAttackSeconds{0.002, 0.008, 0.016, 0.024, 0.038, 0.056, 0.068, 0.080,
                                                0.100, 0.250, 0.500, 0.800, 1.0,   3.0,   5.0,   8.0};

constexpr std::uint8_t kGate = 0x01;
constexpr std::uint8_t kTest = 0x08;
constexpr std::uint8_t kTriangle = 0x10;
constexpr std::uint8_t kSaw = 0x20;
constexpr std::uint8_t kPulse = 0x40;
constexpr std::uint8_t kNoise = 0x80;

}  // namespace

void Voices::write(unsigned reg, std::uint8_t value) {
    if (reg >= 21) {
        return;  // the filter and the volume belong to all voices
    }
    Voice& v = voices_[reg / 7];
    switch (reg % 7) {
        case 0:
            v.frequency = (v.frequency & 0xff00u) | value;
            break;
        case 1:
            v.frequency = (v.frequency & 0x00ffu) | static_cast<unsigned>(value) << 8;
            break;
        case 2:
            v.pulse = (v.pulse & 0xf00u) | value;
            break;
        case 3:
            v.pulse = (v.pulse & 0x0ffu) | static_cast<unsigned>(value & 0x0f) << 8;
            break;
        case 4:
            if ((value & kGate) != 0 && (v.control & kGate) == 0) {
                v.attacking = true;
            }
            v.control = value;
            break;
        case 5:
            v.attack_decay = value;
            break;
        default:
            v.sustain_release = value;
            break;
    }
}

std::array<float, 3> Voices::advance(double seconds, double clock) {
    std::array<float, 3> out{};
    for (std::size_t i = 0; i < voices_.size(); ++i) {
        Voice& v = voices_[i];
        // the envelope: up at the attack's speed, down to the sustain level, and to nothing once the gate closes
        const bool gate = (v.control & kGate) != 0;
        if (gate && v.attacking) {
            v.envelope += seconds / kAttackSeconds[v.attack_decay >> 4];
            if (v.envelope >= 1) {
                v.envelope = 1;
                v.attacking = false;
            }
        } else {
            const double floor = gate ? (v.sustain_release >> 4) / 15.0 : 0.0;
            const double fall = 3 * kAttackSeconds[gate ? v.attack_decay & 0x0f : v.sustain_release & 0x0f];
            if (v.envelope > floor) {
                v.envelope = std::max(floor, v.envelope - seconds / fall);
            }
        }
        if ((v.control & kTest) != 0) {
            v.phase = 0;
            continue;
        }
        const double turns = v.frequency * clock / 16777216.0 * seconds;
        v.phase += turns;
        v.noise_step += static_cast<int>(v.phase * 16) - static_cast<int>((v.phase - turns) * 16);
        v.phase -= std::floor(v.phase);
        double level = 1;
        bool any = false;
        const auto with = [&](double l) {
            level = std::min(level, l);  // more than one wave form: about what the chip's outputs pull each other to
            any = true;
        };
        if ((v.control & kTriangle) != 0) {
            with(v.phase < 0.5 ? 4 * v.phase - 1 : 3 - 4 * v.phase);
        }
        if ((v.control & kSaw) != 0) {
            with(2 * v.phase - 1);
        }
        if ((v.control & kPulse) != 0) {
            with(v.phase * 4096 >= v.pulse ? 1.0 : -1.0);
        }
        if ((v.control & kNoise) != 0) {
            for (; v.noise_step > 0; --v.noise_step) {
                v.noise = (v.noise << 1 | ((v.noise >> 22 ^ v.noise >> 17) & 1u)) & 0x7fffffu;
                v.noise_level = static_cast<float>(v.noise >> 15) / 127.5F - 1;
            }
            with(static_cast<double>(v.noise_level));
        }
        v.noise_step = 0;
        out[i] = any ? static_cast<float>(level * v.envelope) : 0.0F;
    }
    return out;
}

}  // namespace fileem::sid
