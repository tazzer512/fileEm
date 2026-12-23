#pragma once
// The C64's sound chip for img/sid: libsidplayfp's reSIDfp, and a way to skip through a tune. Emulating the chip is
// nearly all of the work of playing one, so while it skips only the C64's processor runs and the chip just keeps what is
// written to it. Built with libsidplayfp (cmake/Libsidplayfp.cmake): it uses that library's inner headers.

#include <cstddef>
#include <sidplayfp/sidbuilder.h>
#include <vector>

namespace fileem::sid {

class ChipBuilder final : public sidbuilder {
public:
    ChipBuilder() : sidbuilder("fileEm") {}
    ~ChipBuilder() override;

    unsigned int availDevices() const override { return 0; }  // as many as are asked for
    unsigned int create(unsigned int sids) override;
    const char* credits() const override { return "reSIDfp"; }
    void filter(bool enable) override;

    /// On: what is rendered has no sound, only its length. Off: the chip gets what the tune wrote last and sounds again
    /// (a note held since before that starts anew: let it settle for a moment).
    void skip(bool on);

    /// Keeps the voices apart (img/sid_voices), one sample of each for every `step` samples rendered; 0: not.
    void keep_voices(std::size_t step);
    /// Moves the oldest `frames` of them out: 3 for each of the `chips` the tune plays on (the engine takes the first of
    /// those made), silence for what isn't there yet.
    void take_voices(std::size_t frames, std::size_t chips, std::vector<float>& out);
};

}  // namespace fileem::sid
