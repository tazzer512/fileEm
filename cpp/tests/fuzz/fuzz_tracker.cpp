// libFuzzer target: tracker modules (img/tracker over libopenmpt, C++ only): load, render a little, seek, render again.
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "img/tracker.h"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    using namespace fileem::tracker;
    std::string error;
    auto module = Module::load({data, size}, error);
    if (!module) {
        return 0;
    }
    std::vector<float> out(2 * 1024);
    // a bounded amount: a module may play for hours
    for (int i = 0; i < 8 && module->render(48000, out.data(), 1024) == 1024; ++i) {
    }
    module->seek(static_cast<double>(module->facts().duration_ms) / 2000.0);
    (void)module->render(22050, out.data(), 512);
    (void)module->position();
    return 0;
}
