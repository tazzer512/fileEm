#pragma once
// Case-insensitive ordering that compares digit runs by value, so "file2" sorts before "file10".

#include <string_view>

namespace fileem::natural_order {

/// Negative, zero or positive. Digit runs of any length compare without integer parsing (leading
/// zeros skipped, then length, then digit by digit); case is folded; equal-looking names fall back
/// to the code point order so only identical strings compare equal. A strict weak ordering.
int compare(std::string_view a, std::string_view b);

inline bool less(std::string_view a, std::string_view b) {
    return compare(a, b) < 0;
}

/// For std::sort and ordered containers.
struct Less {
    bool operator()(std::string_view a, std::string_view b) const { return compare(a, b) < 0; }
};

}  // namespace fileem::natural_order
