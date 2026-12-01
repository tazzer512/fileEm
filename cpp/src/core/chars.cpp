#include "core/chars.h"

#if defined(__APPLE__)
#include <xlocale.h>

#include <cctype>
#include <cerrno>
#include <cstdlib>
#include <string>
#endif

namespace fileem::chars {

#if defined(__APPLE__)

namespace {

locale_t c_locale() {
    static const locale_t locale = newlocale(LC_ALL_MASK, "C", nullptr);
    return locale;
}

bool starts_number(char c) {
    return std::isdigit(static_cast<unsigned char>(c)) != 0 || c == '.' || c == 'i' || c == 'I' || c == 'n' ||
           c == 'N';
}

}  // namespace

std::from_chars_result from_chars(const char* first, const char* last, double& value) {
    const char* p = first;
    if (p != last && *p == '-') {
        ++p;
    }
    if (p == last || !starts_number(*p)) {
        return {first, std::errc::invalid_argument};  // also what strtod would take: spaces, '+'
    }
    // "0x1p3": from_chars reads only the "0" (strtod would read hex)
    if (*p == '0' && p + 1 != last && (p[1] == 'x' || p[1] == 'X')) {
        value = first[0] == '-' ? -0.0 : 0.0;
        return {p + 1, std::errc()};
    }
    const std::string text(first, last);  // strtod needs a terminated string
    char* end = nullptr;
    errno = 0;
    const double parsed = strtod_l(text.c_str(), &end, c_locale());
    if (end == text.c_str()) {
        return {first, std::errc::invalid_argument};
    }
    const char* ptr = first + (end - text.c_str());
    if (errno == ERANGE) {
        return {ptr, std::errc::result_out_of_range};  // value left alone, like from_chars
    }
    value = parsed;
    return {ptr, std::errc()};
}

#else

std::from_chars_result from_chars(const char* first, const char* last, double& value) {
    return std::from_chars(first, last, value);
}

#endif

}  // namespace fileem::chars
