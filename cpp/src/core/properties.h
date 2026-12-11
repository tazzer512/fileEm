#pragma once
// Reader and writer of the .properties format. Text is UTF-8 (std::string); the reader
// follows Properties.load(Reader): `#`/`!` comment lines, `=` / `:` / whitespace separators,
// backslash line continuations, \t \n \r \f and \uXXXX escapes (surrogate pairs included).
// The writer follows Properties.store: sorted keys, `\`, `=`, `:`, `#`, `!`, control characters and
// leading spaces escaped; characters above U+007E either raw (store(Writer), what Session writes
// through a UTF-8 writer) or as \uXXXX (store(OutputStream), pure ASCII, i.e. valid ISO-8859-1).

#include <map>
#include <string>
#include <string_view>

namespace fileem::properties {

using Entries = std::map<std::string, std::string>;

struct Parsed {
    Entries entries;
    /// Empty when the whole text was read; else why reading stopped.
    /// `entries` then holds the complete lines before the problem.
    std::string error;
    bool ok() const { return error.empty(); }
};

/// Reads UTF-8 text. Invalid UTF-8 and malformed \uXXXX escapes stop the reading.
Parsed parse(std::string_view utf8);

/// Writes `#comments`, `#date`, then one `key=value` line per entry. `date` is the second header
/// line as the format's writers print it ("Mon Nov 16 10:11:12 UTC 2026"; see properties_date_now). With
/// `escape_unicode` the output is pure ASCII.
std::string store(const Entries& entries, std::string_view comments, bool escape_unicode, std::string_view date);

/// `Date.toString()` of the current time in UTC.
std::string properties_date_now();

}  // namespace fileem::properties
