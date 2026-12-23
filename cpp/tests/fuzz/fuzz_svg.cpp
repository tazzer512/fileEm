// libFuzzer target: SVG drawings made safe. What comes out has the same length, and making it safe again changes nothing.
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <string_view>

#include "core/svg_safe.h"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    const std::string_view text(reinterpret_cast<const char*>(data), size);
    if (const auto safe = fileem::svg_safe::prepare(text)) {
        const auto again = fileem::svg_safe::prepare(*safe);
        if (safe->size() != size || !again || *again != *safe) {
            std::abort();
        }
    }
    return 0;
}
