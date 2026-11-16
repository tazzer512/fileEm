#include "core/natural_order.h"

#include "core/text.h"

namespace fileem::natural_order {

namespace {

bool is_digit(char c) {
    return c >= '0' && c <= '9';
}

int sign(long long v) {
    return v < 0 ? -1 : v > 0 ? 1 : 0;
}

std::size_t count_code_points(std::string_view s, std::size_t pos) {
    std::size_t n = 0;
    while (pos < s.size()) {
        text::next(s, pos);
        ++n;
    }
    return n;
}

}  // namespace

int compare(std::string_view a, std::string_view b) {
    std::size_t i = 0;
    std::size_t j = 0;
    const std::size_t na = a.size();
    const std::size_t nb = b.size();
    while (i < na && j < nb) {
        if (is_digit(a[i]) && is_digit(b[j])) {
            std::size_t si = i;
            std::size_t sj = j;
            while (si < na && a[si] == '0') {
                ++si;
            }
            while (sj < nb && b[sj] == '0') {
                ++sj;
            }
            std::size_t ei = si;
            std::size_t ej = sj;
            while (ei < na && is_digit(a[ei])) {
                ++ei;
            }
            while (ej < nb && is_digit(b[ej])) {
                ++ej;
            }
            const std::size_t la = ei - si;
            const std::size_t lb = ej - sj;
            if (la != lb) {
                return la < lb ? -1 : 1;
            }
            for (std::size_t k = 0; k < la; ++k) {
                if (a[si + k] != b[sj + k]) {
                    return a[si + k] < b[sj + k] ? -1 : 1;
                }
            }
            i = ei;
            j = ej;
        } else {
            const char32_t fa = text::fold(text::next(a, i));
            const char32_t fb = text::fold(text::next(b, j));
            if (fa != fb) {
                return fa < fb ? -1 : 1;
            }
        }
    }
    const auto rest = static_cast<long long>(count_code_points(a, i)) - static_cast<long long>(count_code_points(b, j));
    if (rest != 0) {
        return sign(rest);
    }
    // same folded text and digit values: decide by the raw code points, so only identical names are equal
    std::size_t p = 0;
    std::size_t q = 0;
    while (p < na && q < nb) {
        const char32_t ca = text::next(a, p);
        const char32_t cb = text::next(b, q);
        if (ca != cb) {
            return ca < cb ? -1 : 1;
        }
    }
    return p < na ? 1 : q < nb ? -1 : 0;
}

}  // namespace fileem::natural_order
