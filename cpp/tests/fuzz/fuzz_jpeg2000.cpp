// libFuzzer target: JPEG 2000 (OpenJPEG behind our size checks).
#include <cstddef>
#include <cstdint>

#include "img/decode.h"
#include "img/jpeg2000.h"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    using namespace fileem::img;
    MemSource source({data, size});
    (void)jpeg2000::decomposition_levels(source);
    for (const int limit : {16, 4096}) {
        MemSource again({data, size});
        try {
            (void)jpeg2000::read(again, limit);
        } catch (const Interrupted&) {
        }
    }
    return 0;
}
