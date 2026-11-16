// libFuzzer target: camera raw containers (TIFF IFDs, CR3 boxes, RAF headers) and EXIF orientation.
#include <cstddef>
#include <cstdint>

#include "img/decode.h"
#include "img/raw.h"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    using namespace fileem::img;
    for (const std::uint32_t min_side : {0u, 100u, UINT32_MAX}) {
        MemSource source({data, size});
        if (const auto p = raw::read(source, min_side)) {
            (void)raw::exif_orientation(p->jpeg);
        }
    }
    (void)raw::exif_orientation({data, size});  // the data as a JPEG
    MemSource whole({data, size});
    (void)decode(whole, "cr2", 64);
    return 0;
}
