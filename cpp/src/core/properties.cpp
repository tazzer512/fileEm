#include "core/properties.h"

#include <array>
#include <chrono>
#include <ctime>

#include "core/text.h"

namespace fileem::properties {

namespace {

bool is_blank_char(char32_t c) {
    return c == ' ' || c == '\t' || c == '\f';
}

int hex_value(char32_t c) {
    if (c >= '0' && c <= '9') {
        return static_cast<int>(c - '0');
    }
    if (c >= 'a' && c <= 'f') {
        return static_cast<int>(c - 'a') + 10;
    }
    if (c >= 'A' && c <= 'F') {
        return static_cast<int>(c - 'A') + 10;
    }
    return -1;
}

// Splits `text` into UTF-16 units like Java's reader would see them... but as code points: the
// only place where the difference shows is \uXXXX, handled in convert().
using Chars = std::vector<char32_t>;

// Properties.loadConvert: escapes of one key or value. Returns false on a malformed \uXXXX.
bool convert(const Chars& in, std::size_t from, std::size_t to, std::string& out) {
    char32_t pending_high = 0;  // a \uD8xx waiting for its low half
    const auto flush_lone = [&] {
        if (pending_high != 0) {
            out += '?';  // Java would hold a lone surrogate and print '?' when encoding it
            pending_high = 0;
        }
    };
    for (std::size_t i = from; i < to;) {
        char32_t c = in[i++];
        if (c != '\\') {
            flush_lone();
            text::append(out, c);
            continue;
        }
        if (i >= to) {
            flush_lone();  // a trailing backslash only happens at the end of a file: dropped
            break;
        }
        c = in[i++];
        if (c == 'u') {
            char32_t value = 0;
            for (int k = 0; k < 4; ++k) {
                const int digit = i < to ? hex_value(in[i]) : -1;
                if (digit < 0) {
                    return false;
                }
                value = (value << 4) | static_cast<char32_t>(digit);
                ++i;
            }
            if (value >= 0xD800 && value <= 0xDBFF) {
                flush_lone();
                pending_high = value;
            } else if (value >= 0xDC00 && value <= 0xDFFF) {
                if (pending_high != 0) {
                    text::append(out, 0x10000 + ((pending_high - 0xD800) << 10) + (value - 0xDC00));
                    pending_high = 0;
                } else {
                    out += '?';
                }
            } else {
                flush_lone();
                text::append(out, value);
            }
            continue;
        }
        flush_lone();
        switch (c) {
            case 't':
                c = '\t';
                break;
            case 'r':
                c = '\r';
                break;
            case 'n':
                c = '\n';
                break;
            case 'f':
                c = '\f';
                break;
            default:
                break;
        }
        text::append(out, c);
    }
    flush_lone();
    return true;
}

// One logical line, as Properties' LineReader returns it (comments and blank lines skipped,
// continuations joined). Returns false at the end of the input.
class LineReader {
public:
    explicit LineReader(const Chars& in) : in_(in) {}

    bool next(Chars& line) {
        line.clear();
        bool skip_white = true;
        bool appended_line_begin = false;
        bool is_new_line = true;
        bool is_comment = false;
        bool preceding_backslash = false;
        bool skip_lf = false;
        for (;;) {
            if (pos_ >= in_.size()) {
                if (is_comment || line.empty()) {
                    return false;
                }
                if (preceding_backslash) {
                    line.pop_back();
                }
                return true;
            }
            const char32_t c = in_[pos_++];
            if (skip_lf) {
                skip_lf = false;
                if (c == '\n') {
                    continue;
                }
            }
            if (skip_white) {
                if (is_blank_char(c)) {
                    continue;
                }
                if (!appended_line_begin && (c == '\r' || c == '\n')) {
                    continue;
                }
                skip_white = false;
                appended_line_begin = false;
            }
            if (is_new_line) {
                is_new_line = false;
                if (c == '#' || c == '!') {
                    is_comment = true;
                    continue;
                }
            }
            if (c != '\n' && c != '\r') {
                line.push_back(c);
                preceding_backslash = c == '\\' ? !preceding_backslash : false;
                continue;
            }
            // end of a natural line
            if (is_comment || line.empty()) {
                is_comment = false;
                is_new_line = true;
                skip_white = true;
                line.clear();
                preceding_backslash = false;
                if (c == '\r') {
                    skip_lf = true;
                }
                continue;
            }
            if (preceding_backslash) {
                line.pop_back();
                skip_white = true;
                appended_line_begin = true;
                preceding_backslash = false;
                if (c == '\r') {
                    skip_lf = true;
                }
                continue;
            }
            if (c == '\r') {
                skip_lf = true;  // consumed together with the next call's first character
                if (pos_ < in_.size() && in_[pos_] == '\n') {
                    ++pos_;
                }
            }
            return true;
        }
    }

private:
    const Chars& in_;
    std::size_t pos_ = 0;
};

void escape(std::string& out, std::string_view value, bool is_key, bool escape_unicode) {
    std::size_t pos = 0;
    bool first = true;
    while (pos < value.size()) {
        char32_t c = text::next(value, pos);
        if (c >= text::kRawByteBase) {
            c = 0xFFFD;  // not valid UTF-8: keep the file readable instead of copying the byte
        }
        switch (c) {
            case ' ':
                if (first || is_key) {
                    out += '\\';
                }
                out += ' ';
                break;
            case '\\':
                out += "\\\\";
                break;
            case '\t':
                out += "\\t";
                break;
            case '\n':
                out += "\\n";
                break;
            case '\r':
                out += "\\r";
                break;
            case '\f':
                out += "\\f";
                break;
            case '=':
            case ':':
            case '#':
            case '!':
                out += '\\';
                out += static_cast<char>(c);
                break;
            default:
                if (c < 0x20 || c > 0x7e) {
                    if (escape_unicode) {
                        static const char* kHex = "0123456789ABCDEF";
                        const auto unit = [&](char32_t u) {
                            out += "\\u";
                            for (int shift = 12; shift >= 0; shift -= 4) {
                                out += kHex[(u >> shift) & 0xF];
                            }
                        };
                        if (c > 0xFFFF) {
                            const char32_t v = c - 0x10000;
                            unit(0xD800 + (v >> 10));
                            unit(0xDC00 + (v & 0x3FF));
                        } else {
                            unit(c);
                        }
                    } else {
                        text::append(out, c);
                    }
                } else {
                    out += static_cast<char>(c);
                }
        }
        first = false;
    }
}

}  // namespace

Parsed parse(std::string_view utf8) {
    Parsed result;
    Chars chars;
    chars.reserve(utf8.size());
    std::size_t pos = 0;
    bool truncated = false;
    while (pos < utf8.size()) {
        const char32_t c = text::next(utf8, pos);
        if (c >= text::kRawByteBase) {
            result.error = "malformed UTF-8 input";
            truncated = true;
            break;
        }
        chars.push_back(c);
    }
    LineReader reader(chars);
    Chars line;
    // Lines complete before invalid bytes are kept; the line cut by them is not.
    std::size_t last_complete = chars.size();
    if (truncated) {
        last_complete = chars.size();
        while (last_complete > 0 && chars[last_complete - 1] != '\n' && chars[last_complete - 1] != '\r') {
            --last_complete;
        }
        chars.resize(last_complete);
    }
    while (reader.next(line)) {
        const std::size_t limit = line.size();
        std::size_t key_len = 0;
        std::size_t value_start = limit;
        bool has_separator = false;
        bool preceding_backslash = false;
        while (key_len < limit) {
            const char32_t c = line[key_len];
            if ((c == '=' || c == ':') && !preceding_backslash) {
                value_start = key_len + 1;
                has_separator = true;
                break;
            }
            if (is_blank_char(c) && !preceding_backslash) {
                value_start = key_len + 1;
                break;
            }
            preceding_backslash = c == '\\' ? !preceding_backslash : false;
            ++key_len;
        }
        while (value_start < limit) {
            const char32_t c = line[value_start];
            if (!is_blank_char(c)) {
                if (!has_separator && (c == '=' || c == ':')) {
                    has_separator = true;
                } else {
                    break;
                }
            }
            ++value_start;
        }
        std::string key;
        std::string value;
        if (!convert(line, 0, key_len, key) || !convert(line, value_start, limit, value)) {
            result.error = "Malformed \\uxxxx encoding.";
            return result;
        }
        result.entries[key] = value;
    }
    return result;
}

std::string store(const Entries& entries, std::string_view comments, bool escape_unicode, std::string_view date) {
    std::string out;
    if (!comments.empty()) {
        out += '#';
        out += comments;
        out += '\n';
    }
    out += '#';
    out += date;
    out += '\n';
    for (const auto& [key, value] : entries) {
        escape(out, key, true, escape_unicode);
        out += '=';
        escape(out, value, false, escape_unicode);
        out += '\n';
    }
    return out;
}

std::string java_date_now() {
    const std::time_t now = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
    std::tm utc{};
#ifdef _WIN32
    gmtime_s(&utc, &now);
#else
    gmtime_r(&now, &utc);
#endif
    static const std::array<const char*, 7> kDays{"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
    static const std::array<const char*, 12> kMonths{"Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                                     "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    const auto two = [](int v) { return std::string(v < 10 ? "0" : "") + std::to_string(v); };
    return std::string(kDays[static_cast<std::size_t>(utc.tm_wday)]) + " " +
           kMonths[static_cast<std::size_t>(utc.tm_mon)] + " " + two(utc.tm_mday) + " " + two(utc.tm_hour) + ":" +
           two(utc.tm_min) + ":" + two(utc.tm_sec) + " UTC " + std::to_string(utc.tm_year + 1900);
}

}  // namespace fileem::properties
