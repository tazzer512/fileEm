// libFuzzer target: C64 SID tunes (img/sid over libsidplayfp, C++ only): load, render a little of every song.
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "img/sid.h"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    using namespace fileem::sid;
    std::string error;
    auto tune = Tune::load({data, size}, error);
    if (!tune) {
        return 0;
    }
    std::vector<float> out(2 * 1024);
    // a bounded amount: a tune plays for ever; a few songs at most
    for (int song = 0; song < tune->songs() && song < 4; ++song) {
        if (tune->select_song(song)) {
            (void)tune->render(22050, out.data(), 1024);
        }
    }
    return 0;
}
