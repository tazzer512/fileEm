// libFuzzer target (C++ only, 2026-12-08): certificates (core/x509 with core/base64), Base64 round trips, and the
// PowerPoint / Excel readers (core/office_docs, the input split into package parts), the archive tree's text. The
// first byte picks what is fed.
#include <cstddef>
#include <cstdint>
#include <map>
#include <span>
#include <string>
#include <string_view>

#include "core/archive_tree.h"
#include "core/base64.h"
#include "core/office_docs.h"
#include "core/x509.h"

namespace {

/// The input as parts of a package: the names the readers ask for, in turn, each taking up to the next 0x00 byte.
fileem::docx::ReadPart parts(std::string_view input, bool excel) {
    static const char* const pptx[] = {"ppt/presentation.xml", "ppt/_rels/presentation.xml.rels",
                                       "ppt/slides/slide1.xml", "ppt/slides/slide2.xml"};
    static const char* const xlsx[] = {"xl/workbook.xml", "xl/_rels/workbook.xml.rels", "xl/sharedStrings.xml",
                                       "xl/worksheets/sheet1.xml"};
    std::map<std::string, std::string> m;
    std::size_t at = 0;
    for (const char* name : excel ? xlsx : pptx) {
        const std::size_t end = std::min(input.find('\0', at), input.size());
        m[name] = std::string(input.substr(at, end - at));
        at = end < input.size() ? end + 1 : end;
    }
    return [m = std::move(m)](const std::string& name) -> std::optional<std::vector<std::uint8_t>> {
        const auto it = m.find(name);
        if (it == m.end()) {
            return std::nullopt;
        }
        return std::vector<std::uint8_t>(it->second.begin(), it->second.end());
    };
}

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size) {
    using namespace fileem;
    if (size == 0) {
        return 0;
    }
    const std::span<const std::uint8_t> rest(data + 1, size - 1);
    const std::string_view text(reinterpret_cast<const char*>(rest.data()), rest.size());
    switch (data[0] % 5) {
        case 0:
            if (const auto d = x509::decode_file(rest)) {
                (void)x509::to_text(*d, 1'800'000'000);
                (void)x509::to_html(*d, 1'800'000'000);
            }
            break;
        case 1: {
            // what decodes, encodes back to something that decodes to the same bytes
            if (const auto bytes = base64::decode(text)) {
                const auto again = base64::decode(base64::encode(*bytes));
                if (!again || *again != *bytes) {
                    __builtin_trap();
                }
            } else if (!base64::first_problem(text)) {
                __builtin_trap();  // the two disagree
            }
            break;
        }
        case 2:
            (void)office_docs::read_pptx(parts(text, false));
            break;
        case 3:
            (void)office_docs::read_xlsx(parts(text, true));
            break;
        default: {
            archive_tree::Listing l;
            l.format = "ZIP";
            std::size_t at = 0;
            while (at < text.size() && l.items.size() < 2000) {
                const std::size_t end = std::min(text.find('\n', at), text.size());
                archive_tree::Item item;
                item.path = std::string(text.substr(at, end - at));
                item.directory = !item.path.empty() && item.path.back() == '/';
                item.size = static_cast<std::int64_t>(item.path.size());
                l.items.push_back(std::move(item));
                at = end + 1;
            }
            (void)archive_tree::to_text(l);
        }
    }
    return 0;
}
