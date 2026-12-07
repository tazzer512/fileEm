#pragma once
// Checking and formatting JSON, XML, YAML and .properties files in the preview (C++ only, asked for 2026-12-07),
// toolkit-free. A check finds the first problem (its line and column); formatting re-indents with the file's own
// indentation and never changes what the file means: every formatter reads its result back and compares it with the
// original (JSON's tokens, XML's structure and text, YAML's documents through yaml-cpp, the properties' entries), and
// refuses when they differ. Nothing here recurses per nesting level, so a deeply nested file can't overflow a stack
// (job threads have small ones on macOS); YAML is nested at most kMaxYamlDepth deep before yaml-cpp reads it.
//
// Text is UTF-8 with '\n' line ends (a '\r' before them is dropped when formatting); a byte order mark is kept.

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

namespace fileem::text_check {

enum class Kind { Json, Xml, Yaml, Properties };

/// The kind of a file by its name: .json; .xml, .xsd, .xsl, .xslt, .xhtml, .pom, .csproj, .plist and other XML
/// extensions; .yaml, .yml; .properties. nullopt for any other file.
std::optional<Kind> kind_for(std::string_view file_name);
/// "JSON", "XML", "YAML", "Properties".
const char* name(Kind kind);

/// A problem: 1-based line and column (columns count characters, not bytes).
struct Problem {
    std::size_t line = 1;
    std::size_t column = 1;
    std::string message;
};

/// How deep YAML may nest (block indentation levels plus open brackets) to be checked at all.
inline constexpr std::size_t kMaxYamlDepth = 100;
/// How deep JSON and XML may nest to be formatted (deeper: the indentation alone would be huge). Checking has no limit.
inline constexpr std::size_t kMaxFormatDepth = 500;

/// The first problem in `text`, or nullopt when it is valid. JSON: RFC 8259, strict (no comments, no trailing
/// commas). XML: well-formed (one root, tags closed in order, quoted attributes once each, known entities, no "--" in
/// comments); not checked against a DTD or schema. YAML: what yaml-cpp reads (YAML 1.2; every document). Properties:
/// what java.util.Properties reads (malformed \uXXXX escapes), plus keys given twice (the later value wins there).
std::optional<Problem> check(Kind kind, std::string_view text);

struct Formatted {
    /// The formatted text, when formatting worked.
    std::optional<std::string> text;
    /// Why not: the problem that makes the text invalid, or why the formatter left it alone.
    std::optional<Problem> problem;
    bool ok() const { return text.has_value(); }
};

/// The text formatted with the file's own indentation (indent_of). JSON: one value per line, "key": value. XML: an
/// element that holds only elements (and comments, instructions) gets each on its own line; an element with text,
/// CDATA or xml:space="preserve" is kept exactly as it is, and so are tags, attributes and comments. YAML: block
/// nesting re-indented by the same step, one space after "-" and after "key:", trailing spaces dropped; comments,
/// quoting, flow collections and block scalars kept. Properties: "key = value", continuation lines indented by the
/// file's own step, comments and blank lines kept, entries in their order. The text keeps whether it ended with a
/// line end.
Formatted format(Kind kind, std::string_view text);

/// The file's indentation step: "\t" when its lines are indented with tabs, else the most common step its nesting
/// goes in (2, 3, 4 or 8 spaces); 2 spaces when nothing is indented (4 for the continuation lines of properties).
std::string indent_of(Kind kind, std::string_view text);

}  // namespace fileem::text_check
