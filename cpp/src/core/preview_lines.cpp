#include "core/preview_lines.h"

#include <algorithm>
#include <array>
#include <optional>
#include <stdexcept>

#include "core/formats.h"
#include "core/preview_text.h"
#include "core/text.h"

namespace fileem::preview {

namespace {

constexpr char32_t ANY = 0xFFFFFFFF;   // '*'
constexpr char32_t ONE = 0xFFFFFFFE;   // '?'

std::vector<char32_t> folded(std::string_view s) {
    std::vector<char32_t> out;
    out.reserve(s.size());
    for (std::size_t pos = 0; pos < s.size();) {
        out.push_back(text::fold(text::next(s, pos)));
    }
    return out;
}

/// The glob over the folded line: the classic two-pointer walk, back to the last '*' on a mismatch (linear-ish,
/// never exponential).
bool glob(const std::vector<char32_t>& p, const std::vector<char32_t>& s) {
    std::size_t pi = 0, si = 0, star = std::string_view::npos, mark = 0;
    while (si < s.size()) {
        if (pi < p.size() && p[pi] != ANY && (p[pi] == ONE || p[pi] == s[si])) {
            ++pi;
            ++si;
        } else if (pi < p.size() && p[pi] == ANY) {
            star = pi++;
            mark = si;
        } else if (star != std::string_view::npos) {
            pi = star + 1;
            si = ++mark;
        } else {
            return false;
        }
    }
    while (pi < p.size() && p[pi] == ANY) {
        ++pi;
    }
    return pi == p.size();
}

bool word_char(char c) {
    const auto u = static_cast<unsigned char>(c);
    return (u >= '0' && u <= '9') || (u >= 'a' && u <= 'z') || (u >= 'A' && u <= 'Z') || u == '_' || u >= 0x80;
}

char lower(char c) {
    return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
}

struct LineEnds {
    std::size_t crlf = 0;
    std::size_t lf = 0;   // '\n' without '\r' before it
    std::size_t cr = 0;   // '\r' not followed by '\n'
};
LineEnds line_ends(std::string_view s) {
    LineEnds e;
    for (std::size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '\n') {
            (i > 0 && s[i - 1] == '\r' ? e.crlf : e.lf)++;
        } else if (s[i] == '\r' && (i + 1 >= s.size() || s[i + 1] != '\n')) {
            ++e.cr;
        }
    }
    return e;
}

bool valid_utf8_bytes(std::string_view s) {
    for (std::size_t pos = 0; pos < s.size();) {
        if (text::next(s, pos) >= text::kRawByteBase) {
            return false;
        }
    }
    return true;
}

}  // namespace

LineMatcher::LineMatcher(std::string_view pattern) {
    if (pattern.empty()) {
        return;
    }
    pattern_.push_back(ANY);
    for (const char32_t c : folded(pattern)) {
        pattern_.push_back(c == U'*' ? ANY : c == U'?' ? ONE : c);
    }
    pattern_.push_back(ANY);
}

bool LineMatcher::matches(std::string_view line) const {
    return pattern_.empty() || glob(pattern_, folded(line));
}

std::vector<std::string> split_lines(std::string_view text) {
    std::vector<std::string> out;
    std::size_t start = 0;
    while (true) {
        const std::size_t nl = text.find('\n', start);
        std::string_view line = text.substr(start, nl == std::string_view::npos ? std::string_view::npos : nl - start);
        if (nl != std::string_view::npos && !line.empty() && line.back() == '\r') {
            line.remove_suffix(1);
        }
        out.emplace_back(line);
        if (nl == std::string_view::npos) {
            break;
        }
        start = nl + 1;
    }
    return out;
}

std::string join_lines(const std::vector<std::string>& lines) {
    std::string out;
    for (std::size_t i = 0; i < lines.size(); ++i) {
        if (i > 0) {
            out += '\n';
        }
        out += lines[i];
    }
    return out;
}

std::size_t line_count(const std::vector<std::string>& lines) {
    return !lines.empty() && lines.back().empty() ? lines.size() - 1 : lines.size();
}

std::vector<std::size_t> matching_lines(const std::vector<std::string>& lines, const LineMatcher& matcher) {
    std::vector<std::size_t> out;
    const std::size_t n = line_count(lines);
    for (std::size_t i = 0; i < n; ++i) {
        if (matcher.matches(lines[i])) {
            out.push_back(i);
        }
    }
    return out;
}

namespace {

std::string_view no_cr(std::string_view s) {
    return !s.empty() && s.back() == '\r' ? s.substr(0, s.size() - 1) : s;
}

/// Pairs (old index, new index) of lines left as they were, in order: the common start and end, and between them the
/// longest common subsequence (when the table stays small; a bigger middle counts as all changed).
std::vector<std::pair<std::size_t, std::size_t>> anchors(const std::vector<std::string_view>& a,
                                                         const std::vector<std::string_view>& b) {
    std::vector<std::pair<std::size_t, std::size_t>> out;
    std::size_t head = 0;
    while (head < a.size() && head < b.size() && a[head] == b[head]) {
        out.emplace_back(head, head);
        ++head;
    }
    std::size_t tail = 0;
    while (tail < a.size() - head && tail < b.size() - head && a[a.size() - 1 - tail] == b[b.size() - 1 - tail]) {
        ++tail;
    }
    const std::size_t n = a.size() - head - tail, m = b.size() - head - tail;
    constexpr std::size_t MAX_CELLS = 4'000'000;
    if (n > 0 && m > 0 && (n + 1) * (m + 1) <= MAX_CELLS) {
        std::vector<std::uint32_t> t((n + 1) * (m + 1), 0);  // t[i][j]: LCS of a[head+i..] and b[head+j..]
        const auto at = [&](std::size_t i, std::size_t j) -> std::uint32_t& { return t[i * (m + 1) + j]; };
        for (std::size_t i = n; i-- > 0;) {
            for (std::size_t j = m; j-- > 0;) {
                at(i, j) = a[head + i] == b[head + j] ? at(i + 1, j + 1) + 1 : std::max(at(i + 1, j), at(i, j + 1));
            }
        }
        std::size_t i = 0, j = 0;
        while (i < n && j < m) {
            if (a[head + i] == b[head + j]) {
                out.emplace_back(head + i, head + j);
                ++i;
                ++j;
            } else if (at(i + 1, j) >= at(i, j + 1)) {
                ++i;
            } else {
                ++j;
            }
        }
    }
    for (std::size_t k = tail; k > 0; --k) {
        out.emplace_back(a.size() - k, b.size() - k);
    }
    return out;
}

}  // namespace

std::vector<std::string> merge_filtered_edit(const std::vector<std::string>& lines, const std::vector<std::size_t>& shown,
                                             const std::vector<std::string>& edited) {
    std::vector<std::string_view> before, now;
    for (const std::size_t i : shown) {
        before.push_back(no_cr(lines.at(i)));
    }
    for (const std::string& e : edited) {
        now.push_back(no_cr(e));
    }
    auto pairs = anchors(before, now);
    // a sentinel at the end closes the last hunk
    pairs.emplace_back(before.size(), now.size());

    std::vector<std::vector<std::string_view>> ahead(lines.size() + 1), behind(lines.size());
    std::vector<bool> removed(lines.size(), false);
    std::size_t old_from = 0, new_from = 0;
    std::optional<std::size_t> previous;  // the last shown line left as it was
    for (const auto& [o, n] : pairs) {
        const std::vector<std::string_view> added(now.begin() + static_cast<std::ptrdiff_t>(new_from),
                                                  now.begin() + static_cast<std::ptrdiff_t>(n));
        if (o > old_from) {
            // shown lines changed or removed: what replaces them goes where the first of them was
            for (std::size_t k = old_from; k < o; ++k) {
                removed[shown[k]] = true;
            }
            auto& slot = ahead[shown[old_from]];
            slot.insert(slot.end(), added.begin(), added.end());
        } else if (!added.empty()) {
            if (previous) {
                auto& slot = behind[*previous];
                slot.insert(slot.end(), added.begin(), added.end());
            } else if (o < before.size()) {
                auto& slot = ahead[shown[o]];
                slot.insert(slot.end(), added.begin(), added.end());
            } else {
                // nothing was shown: at the end (before the empty part after a final line end)
                const std::size_t last = lines.size() > 1 && lines.back().empty() ? lines.size() - 1 : lines.size();
                auto& slot = ahead[last];
                slot.insert(slot.end(), added.begin(), added.end());
            }
        }
        if (o < before.size()) {
            previous = shown[o];
        }
        old_from = o + 1;
        new_from = n + 1;
    }
    std::vector<std::string> out;
    out.reserve(lines.size() + edited.size());
    for (std::size_t i = 0; i <= lines.size(); ++i) {
        for (const std::string_view s : ahead[i]) {
            out.emplace_back(s);
        }
        if (i == lines.size()) {
            break;
        }
        if (!removed[i]) {
            out.emplace_back(no_cr(lines[i]));
        }
        for (const std::string_view s : behind[i]) {
            out.emplace_back(s);
        }
    }
    return out;
}

LogLevel log_level(std::string_view line) {
    static constexpr std::array<std::pair<std::string_view, LogLevel>, 16> kWords{{
        {"error", LogLevel::Error},     {"err", LogLevel::Error},      {"fatal", LogLevel::Error},
        {"critical", LogLevel::Error},  {"crit", LogLevel::Error},     {"severe", LogLevel::Error},
        {"panic", LogLevel::Error},     {"alert", LogLevel::Error},    {"emerg", LogLevel::Error},
        {"exception", LogLevel::Error}, {"warning", LogLevel::Warning}, {"warn", LogLevel::Warning},
        {"debug", LogLevel::Debug},     {"trace", LogLevel::Debug},    {"dbg", LogLevel::Debug},
        {"verbose", LogLevel::Debug},
    }};
    // the first whole word that is a level word decides ("DEBUG: error handled" is debug)
    std::size_t i = 0;
    while (i < line.size()) {
        while (i < line.size() && !word_char(line[i])) {
            ++i;
        }
        const std::size_t start = i;
        while (i < line.size() && word_char(line[i])) {
            ++i;
        }
        const std::size_t n = i - start;
        if (n == 0 || n > 9) {
            continue;
        }
        std::array<char, 9> word{};
        for (std::size_t k = 0; k < n; ++k) {
            word[k] = lower(line[start + k]);
        }
        const std::string_view w(word.data(), n);
        for (const auto& [name, level] : kWords) {
            if (w == name) {
                return level;
            }
        }
    }
    return LogLevel::None;
}

std::optional<Severity> log_severity(std::string_view line) {
    static constexpr std::array<std::pair<std::string_view, Severity>, 19> kWords{{
        {"fatal", Severity::Fatal},     {"critical", Severity::Fatal}, {"crit", Severity::Fatal},
        {"panic", Severity::Fatal},     {"alert", Severity::Fatal},    {"emerg", Severity::Fatal},
        {"emergency", Severity::Fatal}, {"error", Severity::Error},    {"err", Severity::Error},
        {"severe", Severity::Error},    {"exception", Severity::Error}, {"warning", Severity::Warning},
        {"warn", Severity::Warning},    {"info", Severity::Info},      {"notice", Severity::Info},
        {"debug", Severity::Debug},     {"dbg", Severity::Debug},      {"verbose", Severity::Debug},
        {"trace", Severity::Trace},
    }};
    // the first whole word that is a level word decides ("INFO: 0 errors" is info)
    std::size_t i = 0;
    while (i < line.size()) {
        while (i < line.size() && !word_char(line[i])) {
            ++i;
        }
        const std::size_t start = i;
        while (i < line.size() && word_char(line[i])) {
            ++i;
        }
        const std::size_t n = i - start;
        if (n == 0 || n > 9) {
            continue;
        }
        std::array<char, 9> word{};
        for (std::size_t k = 0; k < n; ++k) {
            word[k] = lower(line[start + k]);
        }
        const std::string_view w(word.data(), n);
        for (const auto& [name, level] : kWords) {
            if (w == name) {
                return level;
            }
        }
    }
    return std::nullopt;
}

std::vector<std::size_t> lines_at_level(const std::vector<std::string>& lines, std::optional<Severity> level) {
    std::vector<std::size_t> out;
    const std::size_t n = line_count(lines);
    out.reserve(n);
    std::optional<Severity> current;  // the level of the last entry's first line
    for (std::size_t i = 0; i < n; ++i) {
        const std::string& line = lines[i];
        const bool indented = !line.empty() && (line[0] == ' ' || line[0] == '\t');
        if (!(indented && current)) {  // an indented line continues the entry above, whatever words it holds
            if (const auto own = log_severity(line)) {
                current = own;
            }
        }
        if (!level || current == level) {
            out.push_back(i);
        }
    }
    return out;
}

bool is_log(std::string_view file_name) {
    const std::string name = text::to_lower(file_name);
    if (name.ends_with(".log")) {
        return true;
    }
    // rotated: name.log.1, name.log.12
    const auto dot = name.rfind('.');
    if (dot == std::string::npos || dot + 1 == name.size()) {
        return false;
    }
    for (std::size_t i = dot + 1; i < name.size(); ++i) {
        if (name[i] < '0' || name[i] > '9') {
            return false;
        }
    }
    return std::string_view(name).substr(0, dot).ends_with(".log");
}

std::optional<std::u16string> cut_long_lines(std::u16string_view text, std::size_t always, std::size_t budget) {
    const auto ends_line = [](char16_t c) { return c == u'\n' || c == u'\r' || c == u'\u2029'; };
    std::optional<std::u16string> out;
    for (std::size_t from = 0; from < text.size();) {
        std::size_t to = from;
        while (to < text.size() && !ends_line(text[to])) {
            ++to;
        }
        const std::size_t length = to - from;
        std::size_t keep = length;
        if (length > always) {
            keep = std::min(length, always + budget);
            budget -= keep - always;
        }
        if (keep < length) {
            if (keep > 0 && text[from + keep - 1] >= 0xD800 && text[from + keep - 1] <= 0xDBFF) {
                --keep;  // never half a character
            }
            if (!out) {
                out.emplace(text.substr(0, from));
            }
            out->append(text.substr(from, keep));
            const std::string note = " (this line is " + formats::count(static_cast<std::int64_t>(length)) +
                                     " characters long; only its start is shown)";
            out->append(u" \u2026");
            out->append(note.begin(), note.end());
        } else if (out) {
            out->append(text.substr(from, length));
        }
        if (to < text.size() && out) {
            out->push_back(text[to]);
        }
        from = to + 1;
    }
    return out;
}

std::optional<std::string> edit_refusal(std::string_view loaded, bool truncated) {
    if (truncated) {
        return "Only the start of this file is shown, so it can't be edited here.";
    }
    const LineEnds e = line_ends(loaded);
    if ((e.crlf > 0) + (e.lf > 0) + (e.cr > 0) > 1) {
        return "This file's lines end in different ways; saving it here would change lines you didn't edit.";
    }
    if (e.cr > 0) {
        return "This file's lines end with a lone carriage return, which can't be edited here.";
    }
    return std::nullopt;
}

std::vector<std::uint8_t> encode_edit(std::span<const std::uint8_t> on_disk, std::string_view loaded,
                                      std::string_view edited) {
    if (const auto why = edit_refusal(loaded, false)) {
        throw std::runtime_error(*why);
    }
    if (decode(on_disk, false) != loaded) {
        throw std::runtime_error("The file changed since it was opened. Open it again to see the new version.");
    }
    const bool bom = on_disk.size() >= 3 && on_disk[0] == 0xef && on_disk[1] == 0xbb && on_disk[2] == 0xbf;
    const std::string_view raw(reinterpret_cast<const char*>(on_disk.data()) + (bom ? 3 : 0),
                               on_disk.size() - (bom ? 3 : 0));
    const bool utf8 = valid_utf8_bytes(raw);
    const bool crlf = line_ends(loaded).crlf > 0;

    // the editor's lines, each ending as the file's do
    std::string lines;
    lines.reserve(edited.size() + edited.size() / 16);
    for (std::size_t i = 0; i < edited.size(); ++i) {
        const char c = edited[i];
        if (c == '\r' && i + 1 < edited.size() && edited[i + 1] == '\n') {
            continue;  // "\r\n" from the editor: one line end
        }
        if (c == '\n' && crlf) {
            lines += '\r';
        }
        lines += c;
    }

    std::vector<std::uint8_t> out;
    out.reserve(lines.size() + 3);
    if (bom) {
        out.insert(out.end(), {0xef, 0xbb, 0xbf});
    }
    if (utf8) {
        out.insert(out.end(), lines.begin(), lines.end());
        return out;
    }
    // Latin-1: one byte per character, and only characters it has
    for (std::size_t pos = 0; pos < lines.size();) {
        const char32_t c = text::next(lines, pos);
        if (c > 0xFF) {
            std::string shown;
            text::append(shown, c);
            throw std::runtime_error("This file is saved as Latin-1, which has no \"" + shown +
                                     "\". Remove it to save.");
        }
        out.push_back(static_cast<std::uint8_t>(c));
    }
    return out;
}

// ---- Tab and Shift+Tab while editing ----

std::string edit_indent(std::string_view text, std::optional<text_check::Kind> kind) {
    if (kind) {
        return text_check::indent_of(*kind, text);
    }
    bool indented = false;
    std::size_t start = 0;
    while (start < text.size() && !indented) {
        const std::size_t end = std::min(text.find('\n', start), text.size());
        const std::string_view line = text.substr(start, end - start);
        indented = !line.empty() && (line[0] == '\t' || line[0] == ' ') &&
                   line.find_first_not_of(" \t\r") != std::string_view::npos;
        start = end + 1;
    }
    // the generic count (tabs, or the commonest step of spaces) once something is indented
    return indented ? text_check::indent_of(text_check::Kind::Json, text) : std::string("\t");
}

std::string indent_at(std::size_t column, std::string_view indent) {
    if (indent.empty() || indent[0] == '\t') {
        return "\t";
    }
    return std::string(indent.size() - column % indent.size(), ' ');
}

std::size_t outdent_width(std::string_view line, std::string_view indent) {
    if (!line.empty() && line[0] == '\t') {
        return 1;
    }
    const std::size_t step = indent.empty() || indent[0] == '\t' ? 4 : indent.size();
    std::size_t n = 0;
    while (n < step && n < line.size() && line[n] == ' ') {
        ++n;
    }
    return n;
}

}  // namespace fileem::preview
