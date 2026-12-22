#pragma once
// Apple Pages and Numbers documents for the preview (asked for 2026-12-22): their text, headings, lists and tables as
// HTML and plain text. Two formats share the names .pages and .numbers, both ZIP files: since 2013 the content is in
// Index/*.iwa (Snappy blocks of protobuf messages), before that (iWork '09) in index.xml. Toolkit-free: the caller reads
// the parts `wanted` names. Pictures, charts, shapes and formulas (only their stored results) aren't shown. Bounded for
// hostile files: sizes, counts and depths are limited and nothing recurses per input level.

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "core/docx.h"

namespace fileem::iwork {

/// The most read of one part, of all parts together, and unpacked from all .iwa parts.
inline constexpr std::size_t MAX_PART_BYTES = 64u * 1024 * 1024;
inline constexpr std::size_t MAX_ALL_BYTES = 256u * 1024 * 1024;
inline constexpr std::size_t MAX_UNPACKED_BYTES = 256u * 1024 * 1024;

/// By extension (lower case).
bool is_pages(std::string_view extension);
bool is_numbers(std::string_view extension);

/// Whether a part of the package (its name in the ZIP) is needed by `read`.
bool wanted(std::string_view name);

using Bytes = std::vector<std::uint8_t>;
/// The wanted parts by name.
using Parts = std::map<std::string, Bytes>;

struct Result {
    /// The best there is of these, in this order:
    std::optional<docx::Document> document;
    Bytes pdf;      // the pages as the program that saved the file drew them (Pages '09)
    Bytes picture;  // a picture of the first page (JPEG)
    std::string why_not;  // when there is nothing: why
};

Result read(const Parts& parts, bool numbers);

/// An .iwa part unpacked: Apple's Snappy framing (no stream header, no checksums), at most `limit` bytes; nullopt when it
/// is damaged or longer.
std::optional<Bytes> unpack(std::span<const std::uint8_t> iwa, std::size_t limit);

}  // namespace fileem::iwork
