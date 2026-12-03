#pragma once
// Syntax colours for the text preview (C++ only), toolkit-free: which language a file is in (by its name) and the
// coloured spans of a line. Lines are scanned one at a time, as an editor's highlighter asks for them; a state number
// carries what continues onto the next line (a block comment, a multi-line string, an XML tag). It is a colouring
// aid, not a parser: comments, strings, numbers, keywords and literals in programming languages; keys and values in
// JSON, YAML, properties / INI / TOML; tags, attributes and comments in XML and HTML.

#include <cstddef>
#include <cstdint>
#include <string_view>
#include <vector>

namespace fileem::syntax {

/// What a span is; the preview gives each a theme colour.
enum class Kind : std::uint8_t {
    Comment,
    String,
    Number,
    Keyword,
    Literal,    // true, false, null and the like
    Key,        // a JSON / YAML / properties key
    Tag,        // an XML tag's name and brackets
    Attribute,  // an XML attribute's name; a shell or PHP variable
    Section,    // an INI / TOML [section]
    Meta,       // preprocessor lines, annotations, XML declarations, YAML anchors and tags
};

struct Span {
    std::size_t start = 0;   // in UTF-16 code units of the line
    std::size_t length = 0;
    Kind kind = Kind::Comment;
};

struct Language;

/// The language of a file by its name ("main.cpp", "pom.xml", "Makefile", ".env"), or nullptr when none is known.
const Language* language_for(std::string_view file_name);
/// The language's name, for tooltips and tests ("C++", "JSON", ...).
std::string_view name(const Language& language);

/// The spans of `line` (no line end), in order, not overlapping; plain text has none. `state` is what the line
/// before returned (0 for the first line); the return value is the state for the next line.
int highlight(const Language& language, std::u16string_view line, int state, std::vector<Span>& out);

}  // namespace fileem::syntax
