// libFuzzer target (2026-12-22): what the preview reads itself since then: compiled Java classes (core/java_decompiler),
// STL and OBJ models (core/mesh_files), Pages and Numbers documents (core/iwork) and any file as text or raw
// (core/preview_text). The first byte picks which.
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include "core/iwork.h"
#include "core/java_decompiler.h"
#include "core/mesh_files.h"
#include "core/preview_text.h"

namespace {

/// Every triangle names vertices that are there.
void check(const std::optional<fileem::model3mf::Model>& m) {
    if (!m) {
        return;
    }
    for (const auto& mesh : m->meshes) {
        for (const std::uint32_t v : mesh.triangles) {
            if (v >= mesh.vertices.size() / 3) {
                __builtin_trap();
            }
        }
    }
    (void)m->size_mm();
}

/// `b` as an .iwa part whose Snappy blocks are all literals, so the fuzzer gets at the messages in it.
fileem::iwork::Bytes framed(std::span<const std::uint8_t> b) {
    fileem::iwork::Bytes out;
    for (std::size_t at = 0; at < b.size();) {
        const std::size_t n = std::min<std::size_t>(b.size() - at, 60);
        out.insert(out.end(), {0, static_cast<std::uint8_t>(n + 2), 0, 0, static_cast<std::uint8_t>(n),
                               static_cast<std::uint8_t>((n - 1) << 2)});
        out.insert(out.end(), b.begin() + static_cast<std::ptrdiff_t>(at), b.begin() + static_cast<std::ptrdiff_t>(at + n));
        at += n;
    }
    return out;
}

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    using namespace fileem;
    if (size == 0) {
        return 0;
    }
    const std::span<const std::uint8_t> rest(data + 1, size - 1);
    try {
        switch (data[0] % 8) {
            case 0: {
                java::Options options;
                options.sibling = [&](const std::string&) {
                    return std::optional(std::vector<std::uint8_t>(rest.begin(), rest.end()));
                };
                std::string why;
                const auto d = java::decompile(rest, options, why);
                if (d && d->text.size() > java::MAX_JAVA_BYTES + 65536) {
                    __builtin_trap();
                }
                break;
            }
            case 1:
                check(mesh_files::read_stl(rest));
                break;
            case 2:
                check(mesh_files::read_obj({reinterpret_cast<const char*>(rest.data()), rest.size()}));
                break;
            case 4:
            case 5:
                (void)iwork::read({{"Index/Document.iwa", framed(rest)}}, data[0] % 8 == 5);
                break;
            case 6:
                (void)iwork::read({{"index.xml", iwork::Bytes(rest.begin(), rest.end())}}, false);
                (void)iwork::read({{"index.xml", iwork::Bytes(rest.begin(), rest.end())}}, true);
                (void)iwork::unpack(rest, 1 << 20);
                break;
            default:
                (void)preview::text_of(rest, false);
                (void)preview::text_of(rest, true, true);
                (void)preview::hex_dump(rest);
        }
    } catch (const std::runtime_error&) {
        // a file that is refused
    }
    return 0;
}
