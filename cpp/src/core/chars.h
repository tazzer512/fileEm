#pragma once
// std::from_chars for doubles, everywhere: Apple's libc++ has no floating-point from_chars (deleted), so there it is
// strtod_l in the "C" locale with from_chars' rules on top (no leading spaces or '+', no hex, the same errors).
// Locale independent like the standard one: Qt sets the user's locale, where "0.25" may read as 0.

#include <charconv>
#include <system_error>

namespace fileem::chars {

/// std::from_chars(first, last, value) with chars_format::general.
std::from_chars_result from_chars(const char* first, const char* last, double& value);

}  // namespace fileem::chars
