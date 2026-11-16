#include "core/formats.h"

#include <atomic>
#include <cmath>
#include <ctime>

namespace fileem::formats {

namespace {

std::atomic<char> g_separator{','};

// Decimal formatting that rounds half up like Java's String.format (printf rounds ties to even).
std::string fixed(double v, int decimals) {
    double p = 1;
    for (int i = 0; i < decimals; ++i) {
        p *= 10;
    }
    const auto scaled = static_cast<std::int64_t>(std::floor(v * p + 0.5));
    const auto whole = static_cast<std::int64_t>(p);
    std::string s = std::to_string(scaled / whole);
    if (decimals > 0) {
        std::string frac = std::to_string(scaled % whole);
        s += '.';
        s += std::string(static_cast<std::size_t>(decimals) - frac.size(), '0');
        s += frac;
    }
    return s;
}

std::string format_time(const std::optional<FileTime>& t, const char* pattern) {
    if (!t) {
        return "";
    }
    const std::time_t secs = std::chrono::duration_cast<std::chrono::seconds>(t->time_since_epoch()).count();
    std::tm tm{};
#ifdef _WIN32
    localtime_s(&tm, &secs);
#else
    localtime_r(&secs, &tm);
#endif
    char buf[64];
    const std::size_t n = std::strftime(buf, sizeof buf, pattern, &tm);
    return std::string(buf, n);
}

}  // namespace

void set_group_separator(char c) {
    g_separator = c;
}

char group_separator() {
    return g_separator;
}

std::string size(std::int64_t bytes) {
    static const char* const units[] = {"KB", "MB", "GB", "TB", "PB", "EB"};
    if (bytes < 0) {
        return "";
    }
    if (bytes < 1024) {
        return std::to_string(bytes) + (bytes == 1 ? " byte" : " bytes");
    }
    double v = static_cast<double>(bytes);
    int unit = -1;
    do {
        v /= 1024;
        ++unit;
    } while (v >= 1024 && unit < 5);
    const std::string num = v >= 100 ? fixed(v, 0) : v >= 10 ? fixed(v, 1) : fixed(v, 2);
    return num + " " + units[unit];
}

std::string count(std::int64_t n) {
    std::string digits = std::to_string(n);
    const bool negative = !digits.empty() && digits[0] == '-';
    if (negative) {
        digits.erase(0, 1);
    }
    std::string out;
    for (std::size_t i = 0; i < digits.size(); ++i) {
        if (i > 0 && (digits.size() - i) % 3 == 0) {
            out += g_separator.load();
        }
        out += digits[i];
    }
    return negative ? "-" + out : out;
}

std::string exact(std::int64_t bytes) {
    return count(bytes) + " bytes";
}

std::string size_with_exact(std::int64_t bytes) {
    return bytes < 1024 ? size(bytes) : size(bytes) + " (" + exact(bytes) + ")";
}

std::string date(const std::optional<FileTime>& t) {
    return format_time(t, "%Y-%m-%d %H:%M");
}

std::string date_long(const std::optional<FileTime>& t) {
    return format_time(t, "%Y-%m-%d %H:%M:%S");
}

}  // namespace fileem::formats
