// libFuzzer target: the preview's checks and formatters (core/text_check, C++ only). The first byte picks the kind;
// beyond not crashing, a text that formatted must check clean (keys given twice aside, which properties allow).
#include <cstddef>
#include <cstdint>
#include <string_view>

#include "core/text_check.h"

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    using namespace fileem::text_check;
    if (size == 0) {
        return 0;
    }
    const Kind kinds[] = {Kind::Json, Kind::Xml, Kind::Yaml, Kind::Properties};
    const Kind kind = kinds[data[0] % 4];
    const std::string_view text(reinterpret_cast<const char*>(data + 1), size - 1);
    (void)check(kind, text);
    (void)indent_of(kind, text);
    const Formatted f = format(kind, text);
    if (f.ok() && kind != Kind::Properties && check(kind, *f.text)) {
        __builtin_trap();  // the formatter wrote something its own check refuses
    }
    return 0;
}
