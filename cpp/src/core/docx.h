#pragma once
// Word documents (.docx, .docm, .dotx, .dotm) for the preview (C++ only): the text of word/document.xml with its
// structure (headings, bold / italic / underline / strikethrough, bullet and numbered lists, tables, line breaks),
// as HTML for a rich text view and as plain text. Toolkit-free: the caller reads the package's parts (a ZIP) through
// `ReadPart`. Headings come from the paragraph styles' names in styles.xml ("heading 1", "Title"; the style ids are
// localised, "Kop1" in Dutch Word), list kinds from numbering.xml. Pictures show as "[picture]"; deleted text
// (tracked changes) is left out, inserted text kept. Bounded for hostile files: parts are read up to
// MAX_PART_BYTES and the output stops at MAX_TEXT_BYTES of text.

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace fileem::docx {

inline constexpr std::size_t MAX_PART_BYTES = 64u * 1024 * 1024;
inline constexpr std::size_t MAX_TEXT_BYTES = 1024u * 1024;

/// A part's bytes by its name in the package ("word/document.xml"), nullopt when there is none.
using ReadPart = std::function<std::optional<std::vector<std::uint8_t>>(const std::string& name)>;

struct Document {
    std::string html;        // a whole HTML document (UTF-8), for a rich text view
    std::string text;        // the same as plain text: paragraphs on their own lines, cells split by tabs
    bool truncated = false;  // the document went on past MAX_TEXT_BYTES
};

/// The document, or nullopt when the package has no word/document.xml.
std::optional<Document> read(const ReadPart& read_part);

/// Word's open XML formats by extension (lower case): docx, docm, dotx, dotm.
bool is_docx(std::string_view extension);

}  // namespace fileem::docx
