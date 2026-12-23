// libFuzzer target: Targa pictures.
#include <cstddef>
#include <cstdint>

#include "img/tga.h"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    using namespace fileem::img;
    for (const int limit : {16, 4096}) {
        MemSource source({data, size});
        try {
            (void)tga::read(source, limit);
        } catch (const Error&) {
        }
    }
    return 0;
}
