#pragma once
// UTF-8 helpers for names: decoding to code points (bytes that are not valid UTF-8, as found in
// Linux file names, become private code points above U+10FFFF so nothing is lost and distinct names
// stay distinct), simple Unicode case mapping and whitespace handling. No locale involved.

#include <string>
#include <string_view>
#include <vector>

namespace fileem::text {

/// Code points of values >= this stand for one undecodable byte (value - kRawByteBase).
constexpr char32_t kRawByteBase = 0x110000;

/// Decodes the code point at `pos` and advances it; an invalid or truncated sequence yields one
/// raw byte (see kRawByteBase). Overlong encodings and surrogates are invalid.
char32_t next(std::string_view s, std::size_t& pos);

std::vector<char32_t> decode(std::string_view s);
std::string encode(const std::vector<char32_t>& cps);
void append(std::string& out, char32_t cp);

/// Simple one-to-one case mapping for the scripts file names mostly use (Latin, Greek, Cyrillic,
/// Armenian, fullwidth); anything else maps to itself.
char32_t to_lower(char32_t c);
char32_t to_upper(char32_t c);
/// Case-insensitive comparison key: to_lower(to_upper(c)).
char32_t fold(char32_t c);

std::string to_lower(std::string_view s);
std::string to_upper(std::string_view s);

/// Whitespace: Unicode space separators, line and paragraph separators and the ASCII controls
/// tab, newline, vertical tab, form feed, carriage return and 0x1C-0x1F (no-break spaces excluded).
bool is_space(char32_t c);
/// Empty or only whitespace.
bool is_blank(std::string_view s);
/// Without whitespace at both ends.
std::string strip(std::string_view s);
/// Removes everything <= ' ' at both ends.
std::string trim(std::string_view s);

}  // namespace fileem::text
