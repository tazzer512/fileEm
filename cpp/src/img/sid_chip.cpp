#include "img/sid_chip.h"

#include <array>
#include <cstdint>
#include <deque>
#include <memory>
#include <new>
#include <vector>

#include "residfp/SID.h"
#include "sidemu.h"

#include "img/sid_voices.h"

namespace fileem::sid {

namespace {

class Chip final : public libsidplayfp::sidemu {
public:
    explicit Chip(sidbuilder* builder) : sidemu(builder), samples_(OUTPUTBUFFERSIZE) {
        m_buffer = samples_.data();
        reset(0);
    }

    std::uint8_t read(std::uint_least8_t addr) override {
        clock();
        if (skipping_ && (addr & 0x1f) >= 0x1b) {
            // voice 3's waveform and envelope: tunes take them for chance, and may wait for a change
            noise_ = noise_ * 1664525u + 1013904223u;
            return static_cast<std::uint8_t>(noise_ >> 24);
        }
        return sid_.read(addr);
    }

    void write(std::uint_least8_t addr, std::uint8_t data) override {
        clock();
        const std::size_t at = addr & 0x1f;
        if (at < written_.size()) {
            written_[at] = data;
            voices_.write(static_cast<unsigned>(at), data);
        }
        if (!skipping_) {
            sid_.write(addr, data);
        }
    }

    void reset(std::uint8_t volume) override {
        m_accessClk = 0;
        part_ = 0;
        written_.fill(0);
        written_[0x18] = volume;
        voices_.reset();
        kept_.clear();
        since_voices_ = 0;
        sid_.reset();
        sid_.write(0x18, volume);
    }

    void clock() override {
        const auto cycles = eventScheduler->getTime(libsidplayfp::EVENT_CLOCK_PHI1) - m_accessClk;
        m_accessClk += cycles;
        if (!skipping_) {
            const int n = sid_.clock(static_cast<unsigned int>(cycles), m_buffer + m_bufferpos);
            m_bufferpos += n;
            follow_voices(static_cast<std::size_t>(n));
            return;
        }
        part_ += static_cast<double>(cycles) * samples_per_cycle_;
        for (; part_ >= 1; part_ -= 1) {
            if (m_bufferpos < static_cast<int>(OUTPUTBUFFERSIZE)) {
                m_buffer[m_bufferpos++] = 0;
            }
        }
    }

    void sampling(float systemclock, float freq, SidConfig::sampling_method_t, bool) override {
        samples_per_cycle_ = static_cast<double>(freq) / static_cast<double>(systemclock);
        clock_ = static_cast<double>(systemclock);
        rate_ = static_cast<double>(freq);
        try {
            sid_.setSamplingParameters(systemclock, reSIDfp::RESAMPLE, freq, freq > 44000 ? 20000 : 9 * freq / 20);
            m_status = true;
        } catch (const reSIDfp::SIDError&) {
            m_status = false;
            m_error = ERR_UNSUPPORTED_FREQ;
        }
    }

    void voice(unsigned int num, bool mute) override { sid_.mute(static_cast<int>(num), mute); }

    void model(SidConfig::sid_model_t model, bool digiboost) override {
        const bool new_chip = model == SidConfig::MOS8580;
        sid_.input(new_chip && digiboost ? -32768 : 0);
        sid_.setChipModel(new_chip ? reSIDfp::MOS8580 : reSIDfp::MOS6581);
        m_status = true;
    }

    void filter(bool enable) { sid_.enableFilter(enable); }

    void skip(bool on) {
        if (on == skipping_) {
            return;
        }
        skipping_ = on;
        if (!on) {
            for (std::size_t i = 0; i < written_.size(); ++i) {
                sid_.write(static_cast<int>(i), written_[i]);
            }
        }
    }

    void keep_voices(std::size_t step) {
        step_ = step;
        kept_.clear();
        since_voices_ = 0;
    }

    std::deque<std::array<float, 3>>& kept() { return kept_; }

private:
    void follow_voices(std::size_t samples) {
        if (step_ == 0) {
            return;
        }
        for (since_voices_ += samples; since_voices_ >= step_; since_voices_ -= step_) {
            kept_.push_back(voices_.advance(static_cast<double>(step_) / rate_, clock_));
        }
        while (kept_.size() > kMostKept) {
            kept_.pop_front();
        }
    }

    static constexpr std::size_t kMostKept = 48000;
    Voices voices_;
    std::deque<std::array<float, 3>> kept_;
    std::size_t step_ = 0;
    std::size_t since_voices_ = 0;
    double clock_ = 985248;
    double rate_ = 48000;
    reSIDfp::SID sid_;
    std::vector<short> samples_;
    std::array<std::uint8_t, 0x19> written_{};  // the registers a tune writes
    bool skipping_ = false;
    double samples_per_cycle_ = 0;
    double part_ = 0;  // of the next sample
    std::uint32_t noise_ = 1;
};

}  // namespace

ChipBuilder::~ChipBuilder() {
    remove();
}

unsigned int ChipBuilder::create(unsigned int sids) {
    m_status = true;
    unsigned int made = 0;
    try {
        for (; made < sids; ++made) {
            auto chip = std::make_unique<Chip>(this);
            sidobjs.insert(chip.get());
            static_cast<void>(chip.release());
        }
    } catch (const std::bad_alloc&) {
        m_status = false;
        m_errorBuffer = "not enough memory for the SID emulation";
    }
    return made;
}

void ChipBuilder::filter(bool enable) {
    for (libsidplayfp::sidemu* chip : sidobjs) {
        static_cast<Chip*>(chip)->filter(enable);
    }
}

void ChipBuilder::skip(bool on) {
    for (libsidplayfp::sidemu* chip : sidobjs) {
        static_cast<Chip*>(chip)->skip(on);
    }
}

void ChipBuilder::keep_voices(std::size_t step) {
    for (libsidplayfp::sidemu* chip : sidobjs) {
        static_cast<Chip*>(chip)->keep_voices(step);
    }
}

void ChipBuilder::take_voices(std::size_t frames, std::size_t chips, std::vector<float>& out) {
    chips = std::min(chips, sidobjs.size());
    out.assign(frames * 3 * chips, 0.0F);
    std::size_t first = 0;
    for (libsidplayfp::sidemu* chip : sidobjs) {
        if (first == 3 * chips) {
            break;
        }
        auto& kept = static_cast<Chip*>(chip)->kept();
        for (std::size_t f = 0; f < frames && !kept.empty(); ++f, kept.pop_front()) {
            for (std::size_t v = 0; v < 3; ++v) {
                out[f * 3 * chips + first + v] = kept.front()[v];
            }
        }
        first += 3;
    }
}

}  // namespace fileem::sid
