#pragma once
// Sizes, counts and dates as text. Sizes use binary units with three significant digits; counts and
// exact sizes group digits with ',' (the US format the tests fix; the UI may set another separator).

#include <chrono>
#include <cstdint>
#include <optional>
#include <string>

namespace fileem {

/// A file time: nanoseconds since the Unix epoch (UTC).
using FileTime = std::chrono::sys_time<std::chrono::nanoseconds>;

}  // namespace fileem

namespace fileem::formats {

/// "1.50 KB", "100 KB", "1 byte"; empty for a negative size (unknown, or a folder).
std::string size(std::int64_t bytes);
/// "1,234,567 bytes".
std::string exact(std::int64_t bytes);
/// "1.18 MB (1,234,567 bytes)", just "12 bytes" below 1 KB.
std::string size_with_exact(std::int64_t bytes);
/// "1,000".
std::string count(std::int64_t n);
/// Short and long local date and time, empty for a missing time.
std::string date(const std::optional<FileTime>& t);
std::string date_long(const std::optional<FileTime>& t);

/// The digit group separator of exact() and count() (default ',').
void set_group_separator(char c);
char group_separator();

}  // namespace fileem::formats
