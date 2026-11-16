// libFuzzer target: Netpbm P1-P6.
#include <cstddef>
#include <cstdint>

#include "img/decode.h"
#include "img/netpbm.h"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    using namespace fileem::img;
    for (const int limit : {1, 16, 4096}) {
        MemSource source({data, size});
        try {
            (void)netpbm::read(source, limit);
        } catch (const Interrupted&) {
        }
    }
    MemSource whole({data, size});
    (void)decode(whole, "ppm", 32);
    return 0;
}
