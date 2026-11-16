// libFuzzer target: Photoshop documents (PsdReader port) and the decode glue around them.
#include <cstddef>
#include <cstdint>

#include "img/decode.h"
#include "img/psd.h"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    using namespace fileem::img;
    MemSource source({data, size});
    for (const int limit : {16, 4096}) {
        try {
            (void)psd::read(source, limit);
        } catch (const Error&) {
        } catch (const Interrupted&) {
        }
        MemSource again({data, size});
        (void)decode(again, "psd", limit);
    }
    return 0;
}
