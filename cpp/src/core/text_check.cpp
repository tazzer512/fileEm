#include "core/text_check.h"

#include <yaml-cpp/eventhandler.h>
#include <yaml-cpp/exceptions.h>
#include <yaml-cpp/parser.h>

#include <sstream>

#include <algorithm>
#include <array>
#include <map>
#include <set>
#include <utility>
#include <vector>

#include "core/properties.h"
#include "core/text.h"

namespace fileem::text_check {

namespace {

constexpr std::string_view kBom = "\xEF\xBB\xBF";

/// A problem found at a byte offset (turned into a line and column at the end).
struct Err {
    std::size_t at;
    std::string message;
};

bool is_digit(char c) {
    return c >= '0' && c <= '9';
}

bool is_hex(char c) {
    return is_digit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}

bool is_alpha(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

bool blank(std::string_view s) {
    return std::all_of(s.begin(), s.end(), [](char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; });
}

std::string_view rtrim(std::string_view s) {
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t')) {
        s.remove_suffix(1);
    }
    return s;
}

/// 1-based line and column of a byte offset; columns count characters (UTF-8 lead bytes).
Problem at(std::string_view text, std::size_t offset, std::string message) {
    offset = std::min(offset, text.size());
    Problem p;
    p.message = std::move(message);
    std::size_t line_start = 0;
    for (std::size_t i = 0; i < offset; ++i) {
        if (text[i] == '\n') {
            ++p.line;
            line_start = i + 1;
        }
    }
    p.column = 1;
    for (std::size_t i = line_start; i < offset; ++i) {
        if ((static_cast<unsigned char>(text[i]) & 0xC0) != 0x80) {
            ++p.column;
        }
    }
    return p;
}

std::size_t line_of(std::string_view text, std::size_t offset) {
    return static_cast<std::size_t>(std::count(text.begin(), text.begin() + static_cast<std::ptrdiff_t>(
                                                                              std::min(offset, text.size())),
                                               '\n')) +
           1;
}

/// The offset of the first byte that isn't valid UTF-8.
std::optional<std::size_t> bad_utf8(std::string_view s) {
    std::size_t i = 0;
    while (i < s.size()) {
        const auto c = static_cast<unsigned char>(s[i]);
        std::size_t n = 0;
        char32_t cp = 0;
        if (c < 0x80) {
            ++i;
            continue;
        }
        if ((c & 0xE0) == 0xC0) {
            n = 1;
            cp = c & 0x1F;
        } else if ((c & 0xF0) == 0xE0) {
            n = 2;
            cp = c & 0x0F;
        } else if ((c & 0xF8) == 0xF0) {
            n = 3;
            cp = c & 0x07;
        } else {
            return i;
        }
        for (std::size_t k = 1; k <= n; ++k) {
            if (i + k >= s.size() || (static_cast<unsigned char>(s[i + k]) & 0xC0) != 0x80) {
                return i;
            }
            cp = (cp << 6) | (static_cast<unsigned char>(s[i + k]) & 0x3F);
        }
        const bool overlong = (n == 1 && cp < 0x80) || (n == 2 && cp < 0x800) || (n == 3 && cp < 0x10000);
        if (overlong || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) {
            return i;
        }
        i += n + 1;
    }
    return std::nullopt;
}

/// "'x'" for a printable ASCII character, else the character as it is.
std::string describe(std::string_view s, std::size_t i) {
    if (i >= s.size()) {
        return "the end";
    }
    const auto c = static_cast<unsigned char>(s[i]);
    if (c >= 0x20 && c < 0x7F) {
        return std::string("'") + static_cast<char>(c) + "'";
    }
    if (c < 0x20 || c == 0x7F) {
        static constexpr std::array<char, 16> hex{'0', '1', '2', '3', '4', '5', '6', '7',
                                                  '8', '9', 'A', 'B', 'C', 'D', 'E', 'F'};
        return std::string("character U+00") + hex[c >> 4] + hex[c & 15];
    }
    std::size_t n = 1;
    while (i + n < s.size() && (static_cast<unsigned char>(s[i + n]) & 0xC0) == 0x80) {
        ++n;
    }
    return "'" + std::string(s.substr(i, n)) + "'";
}

/// The text without a byte order mark and with '\r' before '\n' dropped; `bom` says whether it had one.
std::string prepare(std::string_view text, bool& bom) {
    bom = text.starts_with(kBom);
    if (bom) {
        text.remove_prefix(kBom.size());
    }
    std::string out;
    out.reserve(text.size());
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '\r' && i + 1 < text.size() && text[i + 1] == '\n') {
            continue;
        }
        out += text[i];
    }
    return out;
}

std::vector<std::string_view> split(std::string_view s) {
    std::vector<std::string_view> lines;
    std::size_t start = 0;
    while (true) {
        const std::size_t nl = s.find('\n', start);
        if (nl == std::string_view::npos) {
            lines.push_back(s.substr(start));
            break;
        }
        lines.push_back(s.substr(start, nl - start));
        start = nl + 1;
    }
    return lines;  // a text ending with '\n' ends with an empty part
}

std::string repeat(std::string_view unit, std::size_t times) {
    std::string out;
    out.reserve(unit.size() * times);
    for (std::size_t i = 0; i < times; ++i) {
        out += unit;
    }
    return out;
}

/// What the formatters give back: the text (its line end kept or not) or a refusal.
Formatted refused(std::string message) {
    Formatted f;
    f.problem = Problem{1, 1, std::move(message)};
    return f;
}

/// The text ending with one line end, or none, as the original did. Formatters read back exactly this text.
std::string line_end(std::string text, bool ended_with_newline) {
    while (!text.empty() && text.back() == '\n') {
        text.pop_back();
    }
    if (ended_with_newline) {
        text += '\n';
    }
    return text;
}

Formatted done(std::string text, bool ended_with_newline, bool bom) {
    text = line_end(std::move(text), ended_with_newline);
    Formatted f;
    f.text = bom ? std::string(kBom) + text : std::move(text);
    return f;
}

constexpr const char* kChanged = "Formatting would change what this file means, so it was left as it is.";

std::string too_deep_to_format() {
    return "Nested more than " + std::to_string(kMaxFormatDepth) + " levels deep: too deep to format";
}

// ---------------------------------------------------------------- JSON

namespace json {

enum class T { Open, Close, Colon, Comma, Scalar };

struct Tok {
    T type;
    std::size_t begin;
    std::size_t end;
};

bool space(char c) {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r';
}

std::optional<Err> scan_string(std::string_view s, std::size_t& i) {
    const std::size_t start = i;
    std::size_t j = i + 1;
    while (j < s.size()) {
        const char c = s[j];
        if (c == '"') {
            i = j + 1;
            return std::nullopt;
        }
        if (static_cast<unsigned char>(c) < 0x20) {
            return Err{j, c == '\n' ? "The string is not closed on its line (a '\"' is missing)"
                                    : "A control character in a string must be written as an escape like \\t"};
        }
        if (c == '\\') {
            if (j + 1 >= s.size()) {
                break;
            }
            const char e = s[j + 1];
            if (e == 'u') {
                for (std::size_t k = 2; k < 6; ++k) {
                    if (j + k >= s.size() || !is_hex(s[j + k])) {
                        return Err{j, "\\u must be followed by four hex digits"};
                    }
                }
                j += 6;
                continue;
            }
            if (std::string_view("\"\\/bfnrt").find(e) == std::string_view::npos) {
                return Err{j, "Unknown escape \\" + describe(s, j + 1).substr(1, 1) +
                                  " (only \\\" \\\\ \\/ \\b \\f \\n \\r \\t \\u)"};
            }
            j += 2;
            continue;
        }
        ++j;
    }
    return Err{start, "The string is not closed (a '\"' is missing)"};
}

std::optional<Err> scan_number(std::string_view s, std::size_t& i) {
    const std::size_t start = i;
    std::size_t j = i;
    if (s[j] == '-') {
        ++j;
    }
    if (j < s.size() && s[j] == '0') {
        ++j;
        if (j < s.size() && is_digit(s[j])) {
            return Err{start, "A number can't start with 0"};
        }
    } else if (j < s.size() && is_digit(s[j])) {
        while (j < s.size() && is_digit(s[j])) {
            ++j;
        }
    } else {
        return Err{start, "Invalid number"};
    }
    if (j < s.size() && s[j] == '.') {
        ++j;
        if (j >= s.size() || !is_digit(s[j])) {
            return Err{start, "Invalid number: a digit must follow the '.'"};
        }
        while (j < s.size() && is_digit(s[j])) {
            ++j;
        }
    }
    if (j < s.size() && (s[j] == 'e' || s[j] == 'E')) {
        ++j;
        if (j < s.size() && (s[j] == '+' || s[j] == '-')) {
            ++j;
        }
        if (j >= s.size() || !is_digit(s[j])) {
            return Err{start, "Invalid number: a digit must follow the exponent"};
        }
        while (j < s.size() && is_digit(s[j])) {
            ++j;
        }
    }
    if (j < s.size() && (is_alpha(s[j]) || is_digit(s[j]) || s[j] == '.' || s[j] == '_')) {
        return Err{start, "Invalid number"};
    }
    i = j;
    return std::nullopt;
}

/// The tokens of a valid JSON text, or its first problem.
std::optional<Err> lex(std::string_view s, std::vector<Tok>& toks) {
    enum class E { Value, ValueOrEnd, KeyOrEnd, Key, Colon, CommaOrEnd, Done };
    E want = E::Value;
    std::vector<std::pair<char, std::size_t>> open;  // '{' or '[' and where
    const auto after_value = [&] { want = open.empty() ? E::Done : E::CommaOrEnd; };
    std::size_t i = 0;
    while (true) {
        while (i < s.size() && space(s[i])) {
            ++i;
        }
        if (i >= s.size()) {
            break;
        }
        const char c = s[i];
        const std::size_t start = i;
        switch (want) {
            case E::Done:
                return Err{i, "Unexpected " + describe(s, i) + " after the end of the JSON value"};
            case E::Colon:
                if (c != ':') {
                    return Err{i, "Expected ':' after the key"};
                }
                toks.push_back({T::Colon, i, i + 1});
                ++i;
                want = E::Value;
                continue;
            case E::CommaOrEnd: {
                const char close = open.back().first == '{' ? '}' : ']';
                if (c == ',') {
                    toks.push_back({T::Comma, i, i + 1});
                    ++i;
                    want = open.back().first == '{' ? E::Key : E::Value;
                    continue;
                }
                if (c == close) {
                    toks.push_back({T::Close, i, i + 1});
                    ++i;
                    open.pop_back();
                    after_value();
                    continue;
                }
                return Err{i, std::string("Expected ',' or '") + close + "'"};
            }
            case E::KeyOrEnd:
            case E::Key:
                if (c == '}') {
                    if (want == E::Key) {
                        return Err{toks.back().begin, "A comma before '}' is not allowed"};
                    }
                    toks.push_back({T::Close, i, i + 1});
                    ++i;
                    open.pop_back();
                    after_value();
                    continue;
                }
                if (c != '"') {
                    return Err{i, want == E::Key ? "Expected a key in double quotes"
                                                 : "Expected a key in double quotes or '}'"};
                }
                if (auto e = scan_string(s, i)) {
                    return e;
                }
                toks.push_back({T::Scalar, start, i});
                want = E::Colon;
                continue;
            case E::ValueOrEnd:
                if (c == ']') {
                    toks.push_back({T::Close, i, i + 1});
                    ++i;
                    open.pop_back();
                    after_value();
                    continue;
                }
                [[fallthrough]];
            case E::Value:
                if (c == '{' || c == '[') {
                    toks.push_back({T::Open, i, i + 1});
                    open.emplace_back(c, i);
                    ++i;
                    want = c == '{' ? E::KeyOrEnd : E::ValueOrEnd;
                    continue;
                }
                if (c == '"') {
                    if (auto e = scan_string(s, i)) {
                        return e;
                    }
                } else if (c == '-' || is_digit(c)) {
                    if (auto e = scan_number(s, i)) {
                        return e;
                    }
                } else if (is_alpha(c)) {
                    std::size_t j = i;
                    while (j < s.size() && (is_alpha(s[j]) || is_digit(s[j]) || s[j] == '_')) {
                        ++j;
                    }
                    const std::string_view word = s.substr(i, j - i);
                    if (word != "true" && word != "false" && word != "null") {
                        return Err{i, "Unknown word '" + std::string(word) +
                                          "' (strings need double quotes; the words are true, false and null)"};
                    }
                    i = j;
                } else if (c == ']' && !toks.empty() && toks.back().type == T::Comma) {
                    return Err{toks.back().begin, "A comma before ']' is not allowed"};
                } else {
                    return Err{i, "Expected a value, found " + describe(s, i)};
                }
                toks.push_back({T::Scalar, start, i});
                after_value();
                continue;
        }
    }
    if (toks.empty()) {
        return Err{s.size(), "The file holds no JSON value"};
    }
    if (!open.empty()) {
        return Err{s.size(), std::string("The text ends before the '") + open.back().first + "' on line " +
                                 std::to_string(line_of(s, open.back().second)) + " is closed"};
    }
    if (want != E::Done) {
        return Err{s.size(), "The text ends too early"};
    }
    return std::nullopt;
}

std::optional<Problem> check(std::string_view s) {
    std::vector<Tok> toks;
    if (auto e = lex(s, toks)) {
        return at(s, e->at, e->message);
    }
    return std::nullopt;
}

Formatted format(std::string_view s, bool ended, bool bom) {
    std::vector<Tok> toks;
    if (auto e = lex(s, toks)) {
        Formatted f;
        f.problem = at(s, e->at, e->message);
        return f;
    }
    const std::string unit = indent_of(Kind::Json, s);
    std::string out;
    out.reserve(s.size() + s.size() / 4);
    std::size_t depth = 0;
    const auto newline = [&] {
        out += '\n';
        out += repeat(unit, depth);
    };
    for (std::size_t k = 0; k < toks.size(); ++k) {
        const Tok& t = toks[k];
        const std::string_view text = s.substr(t.begin, t.end - t.begin);
        switch (t.type) {
            case T::Open:
                out += text;
                if (k + 1 < toks.size() && toks[k + 1].type == T::Close) {
                    out += s.substr(toks[k + 1].begin, 1);  // {} and [] stay together
                    ++k;
                } else {
                    if (++depth > kMaxFormatDepth) {
                        return refused(too_deep_to_format());
                    }
                    newline();
                }
                break;
            case T::Close:
                --depth;
                newline();
                out += text;
                break;
            case T::Comma:
                out += ',';
                newline();
                break;
            case T::Colon:
                out += ": ";
                break;
            case T::Scalar:
                out += text;
                break;
        }
    }
    out = line_end(std::move(out), ended);
    // read back: the very same tokens
    std::vector<Tok> again;
    if (lex(out, again) || again.size() != toks.size()) {
        return refused(kChanged);
    }
    for (std::size_t k = 0; k < toks.size(); ++k) {
        if (s.substr(toks[k].begin, toks[k].end - toks[k].begin) !=
            std::string_view(out).substr(again[k].begin, again[k].end - again[k].begin)) {
            return refused(kChanged);
        }
    }
    return done(std::move(out), ended, bom);
}

}  // namespace json

// ---------------------------------------------------------------- XML

namespace xml {

enum class N { Decl, Pi, Comment, Doctype, Element, Text, CData };

struct Node {
    N type = N::Text;
    std::size_t begin = 0;
    std::size_t end = 0;  // an element's start tag ends here
    std::size_t close_begin = 0;
    std::size_t close_end = 0;
    int parent = -1;
    std::vector<int> kids;
    bool self_closing = false;
    bool preserve = false;
    std::string name;
};

Node make(N type, std::size_t begin, std::size_t end) {
    Node n;
    n.type = type;
    n.begin = begin;
    n.end = end;
    return n;
}

struct Doc {
    std::vector<Node> nodes;  // in document order
    std::vector<int> top;     // the nodes outside the root, and the root
};

bool name_start(char c) {
    return is_alpha(c) || c == '_' || c == ':' || static_cast<unsigned char>(c) >= 0x80;
}

bool name_char(char c) {
    return name_start(c) || is_digit(c) || c == '-' || c == '.';
}

bool space(char c) {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r';
}

std::size_t scan_name(std::string_view s, std::size_t i) {
    if (i >= s.size() || !name_start(s[i])) {
        return i;
    }
    ++i;
    while (i < s.size() && name_char(s[i])) {
        ++i;
    }
    return i;
}

bool valid_char(unsigned long cp) {
    return cp == 0x9 || cp == 0xA || cp == 0xD || (cp >= 0x20 && cp <= 0xD7FF) || (cp >= 0xE000 && cp <= 0xFFFD) ||
           (cp >= 0x10000 && cp <= 0x10FFFF);
}

/// The references ('&') in [begin, end): character references and the five predefined entities (any named one when
/// the file has a DOCTYPE, which may declare them).
std::optional<Err> check_refs(std::string_view s, std::size_t begin, std::size_t end, bool any_entity) {
    const std::string_view range = s.substr(begin, end - begin);  // never searched past `end`: many text nodes
    for (std::size_t r = range.find('&'); r != std::string_view::npos; r = range.find('&', r + 1)) {
        const std::size_t i = begin + r;
        std::size_t j = i + 1;
        if (j < end && s[j] == '#') {
            ++j;
            const bool hex = j < end && s[j] == 'x';
            if (hex) {
                ++j;
            }
            const std::size_t digits = j;
            unsigned long cp = 0;
            while (j < end && (hex ? is_hex(s[j]) : is_digit(s[j]))) {
                const char c = s[j];
                const unsigned long d = is_digit(c) ? static_cast<unsigned long>(c - '0')
                                                    : static_cast<unsigned long>((c | 0x20) - 'a' + 10);
                cp = std::min(cp * (hex ? 16UL : 10UL) + d, 0x110000UL);
                ++j;
            }
            if (j == digits || j >= end || s[j] != ';') {
                return Err{i, "Invalid character reference (like &#65; or &#x41;)"};
            }
            if (!valid_char(cp)) {
                return Err{i, "The character reference names a character XML doesn't allow"};
            }
            continue;
        }
        const std::size_t name_end = scan_name(s, j);
        if (name_end == j || name_end >= end || s[name_end] != ';') {
            return Err{i, "'&' must start a reference like &amp; (write a lone & as &amp;)"};
        }
        const std::string_view name = s.substr(j, name_end - j);
        if (!any_entity && name != "amp" && name != "lt" && name != "gt" && name != "quot" && name != "apos") {
            return Err{i, "Unknown entity &" + std::string(name) + ";"};
        }
    }
    return std::nullopt;
}

std::optional<Err> check_chars(std::string_view s) {
    for (std::size_t i = 0; i < s.size(); ++i) {
        const auto c = static_cast<unsigned char>(s[i]);
        if (c < 0x20 && c != '\t' && c != '\n' && c != '\r') {
            return Err{i, "The " + describe(s, i) + " is not allowed in XML"};
        }
        if (c == 0xEF && i + 2 < s.size() && static_cast<unsigned char>(s[i + 1]) == 0xBF &&
            (static_cast<unsigned char>(s[i + 2]) == 0xBE || static_cast<unsigned char>(s[i + 2]) == 0xBF)) {
            return Err{i, "The characters U+FFFE and U+FFFF are not allowed in XML"};
        }
    }
    return std::nullopt;
}

std::optional<Err> parse(std::string_view s, Doc& d) {
    if (auto e = check_chars(s)) {
        return e;
    }
    std::vector<int> open;
    bool root_seen = false;
    bool root_done = false;
    bool doctype = false;
    const auto add = [&](Node n) {
        const int idx = static_cast<int>(d.nodes.size());
        n.parent = open.empty() ? -1 : open.back();
        if (n.parent < 0) {
            d.top.push_back(idx);
        } else {
            d.nodes[static_cast<std::size_t>(n.parent)].kids.push_back(idx);
        }
        d.nodes.push_back(std::move(n));
        return idx;
    };
    const auto starts = [&](std::size_t i, std::string_view what) { return s.substr(i, what.size()) == what; };
    std::size_t i = 0;
    while (i < s.size()) {
        if (s[i] != '<') {
            std::size_t j = s.find('<', i);
            if (j == std::string_view::npos) {
                j = s.size();
            }
            if (open.empty()) {
                for (std::size_t k = i; k < j; ++k) {
                    if (!space(s[k])) {
                        return Err{k, root_done ? "Text after the root element" : "Text outside the root element"};
                    }
                }
            } else {
                const std::size_t cdata_end = s.substr(i, j - i).find("]]>");
                if (cdata_end != std::string_view::npos) {
                    return Err{i + cdata_end, "']]>' is not allowed in text"};
                }
                if (auto e = check_refs(s, i, j, doctype)) {
                    return e;
                }
                add(make(N::Text, i, j));
            }
            i = j;
            continue;
        }
        if (starts(i, "<?")) {
            const std::size_t close = s.find("?>", i + 2);
            if (close == std::string_view::npos) {
                return Err{i, "The processing instruction is not closed with '?>'"};
            }
            const std::size_t name_end = scan_name(s, i + 2);
            if (name_end == i + 2) {
                return Err{i + 2, "Expected the instruction's name after '<?'"};
            }
            if (name_end != close && !space(s[name_end])) {
                return Err{name_end, "Expected a space after the instruction's name"};
            }
            const std::string target = text::to_lower(s.substr(i + 2, name_end - i - 2));
            if (target == "xml" && i != 0) {
                return Err{i, "The XML declaration (<?xml ...?>) may only come first in the file"};
            }
            add(make(target == "xml" ? N::Decl : N::Pi, i, close + 2));
            i = close + 2;
            continue;
        }
        if (starts(i, "<!--")) {
            const std::size_t close = s.find("-->", i + 4);
            if (close == std::string_view::npos) {
                return Err{i, "The comment is not closed with '-->'"};
            }
            const std::size_t dashes = s.find("--", i + 4);
            if (dashes < close) {
                return Err{dashes, "'--' is not allowed inside a comment"};
            }
            add(make(N::Comment, i, close + 3));
            i = close + 3;
            continue;
        }
        if (starts(i, "<![CDATA[")) {
            if (open.empty()) {
                return Err{i, "A CDATA section is only allowed inside the root element"};
            }
            const std::size_t close = s.find("]]>", i + 9);
            if (close == std::string_view::npos) {
                return Err{i, "The CDATA section is not closed with ']]>'"};
            }
            add(make(N::CData, i, close + 3));
            i = close + 3;
            continue;
        }
        if (starts(i, "<!DOCTYPE")) {
            if (root_seen) {
                return Err{i, "The DOCTYPE must come before the root element"};
            }
            if (doctype) {
                return Err{i, "Only one DOCTYPE is allowed"};
            }
            std::size_t j = i + 9;
            int depth = 0;
            char quote = 0;
            for (; j < s.size(); ++j) {
                const char c = s[j];
                if (quote != 0) {
                    if (c == quote) {
                        quote = 0;
                    }
                } else if (depth > 0 && (starts(j, "<!--") || starts(j, "<?"))) {
                    // a comment or instruction in the internal subset: its quotes are text (an "'id'" in a comment)
                    const bool comment = starts(j, "<!--");
                    const std::size_t end = s.find(comment ? "-->" : "?>", j + (comment ? 4 : 2));
                    if (end == std::string_view::npos) {
                        return Err{j, comment ? "The comment is not closed with '-->'"
                                              : "The processing instruction is not closed with '?>'"};
                    }
                    j = end + (comment ? 2 : 1);
                } else if (c == '"' || c == '\'') {
                    quote = c;
                } else if (c == '[') {
                    ++depth;
                } else if (c == ']') {
                    --depth;
                } else if (c == '>' && depth <= 0) {
                    break;
                }
            }
            if (j >= s.size()) {
                return Err{i, "The DOCTYPE is not closed with '>'"};
            }
            doctype = true;
            add(make(N::Doctype, i, j + 1));
            i = j + 1;
            continue;
        }
        if (starts(i, "<!")) {
            return Err{i, "Unexpected '<!' (a comment starts with '<!--')"};
        }
        if (starts(i, "</")) {
            const std::size_t name_end = scan_name(s, i + 2);
            if (name_end == i + 2) {
                return Err{i + 2, "Expected a tag name after '</'"};
            }
            const std::string name(s.substr(i + 2, name_end - i - 2));
            std::size_t k = name_end;
            while (k < s.size() && space(s[k])) {
                ++k;
            }
            if (k >= s.size() || s[k] != '>') {
                return Err{k, "Expected '>' to close the end tag </" + name + ">"};
            }
            if (open.empty()) {
                return Err{i, "The end tag </" + name + "> closes no open element"};
            }
            Node& o = d.nodes[static_cast<std::size_t>(open.back())];
            if (o.name != name) {
                return Err{i, "Expected </" + o.name + "> (opened on line " + std::to_string(line_of(s, o.begin)) +
                                  ") but found </" + name + ">"};
            }
            o.close_begin = i;
            o.close_end = k + 1;
            open.pop_back();
            root_done = open.empty();
            i = k + 1;
            continue;
        }
        // a start tag
        const std::size_t name_end = scan_name(s, i + 1);
        if (name_end == i + 1) {
            return Err{i, "'<' must start a tag (write a lone < as &lt;)"};
        }
        if (open.empty() && root_done) {
            return Err{i, "Only one root element is allowed"};
        }
        Node node = make(N::Element, i, 0);
        node.name = std::string(s.substr(i + 1, name_end - i - 1));
        std::vector<std::string_view> attributes;
        std::size_t k = name_end;
        while (true) {
            const std::size_t before = k;
            while (k < s.size() && space(s[k])) {
                ++k;
            }
            if (k >= s.size()) {
                return Err{i, "The tag <" + node.name + " is not closed with '>'"};
            }
            if (s[k] == '>') {
                node.end = k + 1;
                break;
            }
            if (starts(k, "/>")) {
                node.end = k + 2;
                node.self_closing = true;
                break;
            }
            if (k == before) {
                return Err{k, name_start(s[k]) ? "Expected a space before the attribute"
                                                : "Unexpected " + describe(s, k) + " in the tag <" + node.name + ">"};
            }
            const std::size_t attr_end = scan_name(s, k);
            if (attr_end == k) {
                return Err{k, "Unexpected " + describe(s, k) + " in the tag <" + node.name + ">"};
            }
            const std::string_view attr = s.substr(k, attr_end - k);
            if (std::find(attributes.begin(), attributes.end(), attr) != attributes.end()) {
                return Err{k, "The attribute " + std::string(attr) + " is given twice"};
            }
            attributes.push_back(attr);
            k = attr_end;
            while (k < s.size() && space(s[k])) {
                ++k;
            }
            if (k >= s.size() || s[k] != '=') {
                return Err{k, "Expected '=' after the attribute " + std::string(attr)};
            }
            ++k;
            while (k < s.size() && space(s[k])) {
                ++k;
            }
            if (k >= s.size() || (s[k] != '"' && s[k] != '\'')) {
                return Err{k, "The value of " + std::string(attr) + " must be in quotes"};
            }
            const std::size_t value_end = s.find(s[k], k + 1);
            if (value_end == std::string_view::npos) {
                return Err{k, "The value of " + std::string(attr) + " is not closed"};
            }
            const std::size_t lt = s.find('<', k + 1);
            if (lt < value_end) {
                return Err{lt, "'<' is not allowed in an attribute value (write it as &lt;)"};
            }
            if (auto e = check_refs(s, k + 1, value_end, doctype)) {
                return e;
            }
            if (attr == "xml:space" && s.substr(k + 1, value_end - k - 1) == "preserve") {
                node.preserve = true;
            }
            k = value_end + 1;
        }
        const bool self = node.self_closing;
        const std::size_t end = node.end;
        const int idx = add(std::move(node));
        root_seen = true;
        if (!self) {
            open.push_back(idx);
        } else if (open.empty()) {
            root_done = true;
        }
        i = end;
    }
    if (!open.empty()) {
        const Node& o = d.nodes[static_cast<std::size_t>(open.back())];
        return Err{o.begin, "The element <" + o.name + "> is not closed"};
    }
    if (!root_seen) {
        return Err{s.size(), "The file has no root element"};
    }
    return std::nullopt;
}

std::optional<Problem> check(std::string_view s) {
    Doc d;
    if (auto e = parse(s, d)) {
        return at(s, e->at, e->message);
    }
    return std::nullopt;
}

bool whitespace_text(std::string_view s, const Node& n) {
    return n.type == N::Text && blank(s.substr(n.begin, n.end - n.begin));
}

/// What formatting must keep: every node but whitespace-only text, with its parent's place in this list and its own
/// text (an element's start tag).
std::vector<std::string> canonical(std::string_view s, const Doc& d) {
    std::vector<std::string> out;
    std::vector<int> place(d.nodes.size(), -1);
    for (std::size_t k = 0; k < d.nodes.size(); ++k) {
        const Node& n = d.nodes[k];
        if (whitespace_text(s, n)) {
            continue;
        }
        place[k] = static_cast<int>(out.size());
        const int parent = n.parent < 0 ? -1 : place[static_cast<std::size_t>(n.parent)];
        out.push_back(std::to_string(static_cast<int>(n.type)) + ":" + std::to_string(parent) + ":" +
                      std::string(s.substr(n.begin, n.end - n.begin)));
    }
    return out;
}

Formatted format(std::string_view s, bool ended, bool bom) {
    Doc d;
    if (auto e = parse(s, d)) {
        Formatted f;
        f.problem = at(s, e->at, e->message);
        return f;
    }
    const std::string unit = indent_of(Kind::Xml, s);
    // kept as it is: an element with text or CDATA in it, or xml:space="preserve"
    std::vector<bool> as_is(d.nodes.size(), false);
    for (std::size_t k = 0; k < d.nodes.size(); ++k) {
        const Node& n = d.nodes[k];
        if (n.type == N::Element) {
            as_is[k] = n.preserve;
        }
        if (n.parent >= 0 && (n.type == N::CData || (n.type == N::Text && !whitespace_text(s, n)))) {
            as_is[static_cast<std::size_t>(n.parent)] = true;
        }
    }
    const auto significant = [&](int k) { return !whitespace_text(s, d.nodes[static_cast<std::size_t>(k)]); };
    std::string out;
    out.reserve(s.size() + s.size() / 4);
    const auto line = [&](std::size_t depth, std::string_view a, std::string_view b = {}) {
        out += repeat(unit, depth);
        out += a;
        out += b;
        out += '\n';
    };
    struct Frame {
        int node;
        std::size_t next;  // the next child to look at; npos: the node itself isn't written yet
    };
    constexpr std::size_t kStart = static_cast<std::size_t>(-1);
    for (const int t : d.top) {
        std::vector<Frame> stack{{t, kStart}};
        while (!stack.empty()) {
            const std::size_t depth = stack.size() - 1;
            Frame& f = stack.back();
            const Node& n = d.nodes[static_cast<std::size_t>(f.node)];
            if (f.next == kStart) {
                if (n.type != N::Element || n.self_closing) {
                    line(depth, s.substr(n.begin, n.end - n.begin));
                    stack.pop_back();
                    continue;
                }
                if (as_is[static_cast<std::size_t>(f.node)]) {
                    line(depth, s.substr(n.begin, n.close_end - n.begin));
                    stack.pop_back();
                    continue;
                }
                if (std::none_of(n.kids.begin(), n.kids.end(), significant)) {
                    line(depth, s.substr(n.begin, n.end - n.begin),
                         s.substr(n.close_begin, n.close_end - n.close_begin));  // <a>  </a> becomes <a></a>
                    stack.pop_back();
                    continue;
                }
                if (depth >= kMaxFormatDepth) {
                    return refused(too_deep_to_format());
                }
                line(depth, s.substr(n.begin, n.end - n.begin));
                f.next = 0;
            }
            while (f.next < n.kids.size() && !significant(n.kids[f.next])) {
                ++f.next;
            }
            if (f.next < n.kids.size()) {
                const int kid = n.kids[f.next++];
                stack.push_back({kid, kStart});  // f is not used after this
                continue;
            }
            line(depth, s.substr(n.close_begin, n.close_end - n.close_begin));
            stack.pop_back();
        }
    }
    out = line_end(std::move(out), ended);
    Doc again;
    if (parse(out, again) || canonical(s, d) != canonical(out, again)) {
        return refused(kChanged);
    }
    return done(std::move(out), ended, bom);
}

}  // namespace xml

// ---------------------------------------------------------------- YAML

namespace yaml {

std::size_t indent(std::string_view line) {
    std::size_t i = 0;
    while (i < line.size() && line[i] == ' ') {
        ++i;
    }
    return i;
}

/// What a line leaves open for the next ones: a quoted string not closed yet (and where it opened), or brackets.
struct Scan {
    char quote = 0;
    std::size_t quote_line = 0;    // 0-based
    std::size_t quote_column = 0;  // 0-based, in bytes
    int flow = 0;
    int max_flow = 0;
};

/// Goes through a node's text (`text` starts where a value may start, at column `column` of line `line`) and updates
/// the open quotes and brackets; returns where a comment starts (npos: none). A quote opens a string only where a
/// value starts: at the start, or inside brackets after '[', '{', ',' or ':' ("it's" and "a 'b" are plain text).
std::size_t scan(std::string_view text, Scan& st, std::size_t line = 0, std::size_t column = 0) {
    char before = 0;  // the last character that isn't a space (0: none on this line yet)
    for (std::size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];
        if (st.quote == '"') {
            if (c == '\\') {
                ++i;
            } else if (c == '"') {
                st.quote = 0;
                before = c;
            }
            continue;
        }
        if (st.quote == '\'') {
            if (c == '\'') {
                if (i + 1 < text.size() && text[i + 1] == '\'') {
                    ++i;
                } else {
                    st.quote = 0;
                    before = c;
                }
            }
            continue;
        }
        if (c == ' ' || c == '\t') {
            continue;
        }
        if (c == '#' && (i == 0 || text[i - 1] == ' ' || text[i - 1] == '\t')) {
            return i;
        }
        const bool value_start = before == 0 || (st.flow > 0 && std::string_view("[{,:").find(before) !=
                                                                     std::string_view::npos);
        if ((c == '"' || c == '\'') && value_start) {
            st.quote = c;
            st.quote_line = line;
            st.quote_column = column + i;
        } else if ((c == '[' || c == '{') && (value_start || st.flow > 0)) {
            ++st.flow;
            st.max_flow = std::max(st.max_flow, st.flow);
        } else if ((c == ']' || c == '}') && st.flow > 0) {
            --st.flow;
        }
        before = c;
    }
    return std::string_view::npos;
}

/// The ':' that ends a mapping key at the start of `text` (npos: the text is no "key: value").
std::size_t key_colon(std::string_view text) {
    if (text.empty()) {
        return std::string_view::npos;
    }
    std::size_t i = 0;
    const char first = text[0];
    if (first == '"' || first == '\'') {
        std::size_t k = 1;
        for (; k < text.size(); ++k) {
            const char c = text[k];
            if (first == '"' && c == '\\') {
                ++k;
            } else if (c == first) {
                if (first == '\'' && k + 1 < text.size() && text[k + 1] == '\'') {
                    ++k;
                } else {
                    break;
                }
            }
        }
        if (k >= text.size()) {
            return std::string_view::npos;
        }
        i = k + 1;
        while (i < text.size() && text[i] == ' ') {
            ++i;
        }
        return i < text.size() && text[i] == ':' && (i + 1 == text.size() || text[i + 1] == ' ')
                   ? i
                   : std::string_view::npos;
    }
    if (std::string_view("[{&*!|>#%@`?").find(first) != std::string_view::npos) {
        return std::string_view::npos;
    }
    for (; i < text.size(); ++i) {
        if (text[i] == '#' && i > 0 && (text[i - 1] == ' ' || text[i - 1] == '\t')) {
            return std::string_view::npos;
        }
        if (text[i] == ':' && (i + 1 == text.size() || text[i + 1] == ' ' || text[i + 1] == '\t')) {
            return i;
        }
    }
    return std::string_view::npos;
}

/// "|", ">-", "|2+" and the like, after optional anchors and tags.
bool block_scalar(std::string_view value) {
    while (!value.empty() && (value[0] == '&' || value[0] == '!')) {
        const std::size_t sp = value.find(' ');
        if (sp == std::string_view::npos) {
            return false;
        }
        value.remove_prefix(sp);
        while (!value.empty() && value[0] == ' ') {
            value.remove_prefix(1);
        }
    }
    if (value.empty() || (value[0] != '|' && value[0] != '>')) {
        return false;
    }
    return std::all_of(value.begin() + 1, value.end(), [](char c) { return c == '-' || c == '+' || is_digit(c); });
}

/// Only anchors and tags (a block node follows on the next lines).
bool properties_only(std::string_view value) {
    while (!value.empty()) {
        if (value[0] != '&' && value[0] != '!') {
            return false;
        }
        const std::size_t sp = value.find(' ');
        if (sp == std::string_view::npos) {
            return true;
        }
        value.remove_prefix(sp);
        while (!value.empty() && value[0] == ' ') {
            value.remove_prefix(1);
        }
    }
    return true;
}

/// One pass over the lines that knows what each line is: block scalar text, the rest of a quoted string or of
/// brackets, the rest of a plain scalar, a comment, or a node of its own (re-indented by `step` and tidied). It gives
/// the re-indented lines, how deep the nesting goes and a quoted string left open at the end (which yaml-cpp lets
/// pass), or why it can't format.
struct Layout {
    std::vector<std::string> lines;
    std::size_t depth = 0;
    std::optional<Problem> unclosed;
    std::optional<std::string> cannot;
};

Layout layout(std::string_view s, std::size_t step) {
    Layout result;
    struct Col {
        std::size_t old_col;
        std::size_t new_col;
    };
    std::vector<Col> stack;
    bool in_block = false;
    std::size_t block_owner = 0;
    long block_shift = 0;
    Scan open;
    long open_shift = 0;
    bool in_plain = false;
    std::size_t plain_owner = 0;
    long plain_shift = 0;
    std::vector<std::string>& out = result.lines;
    const auto shifted = [](std::string_view line, long by) {
        const std::size_t in = indent(line);
        const long to = std::max(0L, static_cast<long>(in) + by);
        return std::string(static_cast<std::size_t>(to), ' ') + std::string(line.substr(in));
    };
    const auto comment_col = [&](std::size_t in) -> std::size_t {
        for (auto it = stack.rbegin(); it != stack.rend(); ++it) {
            if (it->old_col == in) {
                return it->new_col;
            }
            if (it->old_col < in) {
                return it->new_col + step;
            }
        }
        return 0;
    };
    const auto deeper = [&](std::size_t levels) { result.depth = std::max(result.depth, levels); };
    const auto lines = split(s);
    for (std::size_t n = 0; n < lines.size(); ++n) {
        const std::string_view line = lines[n];
        const std::size_t in = indent(line);
        const std::string_view rest = line.substr(in);
        const bool empty = blank(rest);
        if (in_block) {
            if (empty) {
                out.push_back(in > block_owner ? shifted(line, block_shift) : std::string());
                continue;
            }
            if (in > block_owner) {
                out.push_back(shifted(line, block_shift));
                continue;
            }
            in_block = false;
        }
        if (open.quote != 0 || open.flow > 0) {
            out.push_back(shifted(line, open_shift));
            scan(rest, open, n, in);
            deeper(stack.size() + static_cast<std::size_t>(open.max_flow));
            continue;
        }
        if (in_plain) {
            if (empty) {
                out.emplace_back();
                continue;
            }
            if (in > plain_owner && rest[0] != '#') {
                out.push_back(shifted(rtrim(line), plain_shift));
                continue;
            }
            in_plain = false;
        }
        if (empty) {
            out.emplace_back();
            continue;
        }
        if (rest[0] == '#') {
            out.push_back(std::string(comment_col(in), ' ') + std::string(rtrim(rest)));
            continue;
        }
        const bool marker = (rest.starts_with("---") || rest.starts_with("...")) && (rest.size() == 3 || rest[3] == ' ');
        if (in == 0 && (marker || rest[0] == '%')) {
            if (marker) {
                const std::string_view after = rest.substr(3);
                const std::size_t p = after.find_first_not_of(' ');
                if (p != std::string_view::npos && after[p] != '#' && !result.cannot) {
                    result.cannot = "Formatting can't handle content on the same line as '---'; nothing was changed.";
                }
            }
            out.emplace_back(rtrim(rest));
            stack.clear();
            continue;
        }
        if ((rest.starts_with("? ") || rest == "?" || rest.starts_with(": ")) && !result.cannot) {
            result.cannot = "Formatting doesn't handle complex keys ('? '); nothing was changed.";
        }
        // the line's place: the same as a line above at its column, else one step deeper than the one it is in
        while (!stack.empty() && stack.back().old_col > in) {
            stack.pop_back();
        }
        std::size_t col_new = 0;
        if (!stack.empty() && stack.back().old_col == in) {
            col_new = stack.back().new_col;
        } else {
            col_new = stack.empty() ? 0 : stack.back().new_col + step;
            stack.push_back({in, col_new});
        }
        std::string text(col_new, ' ');
        std::size_t col_old = in;
        std::string_view node = rest;
        // "- " items: one space after each dash; what follows is a column of its own
        while (!node.empty() && node[0] == '-' && (node.size() == 1 || node[1] == ' ')) {
            std::size_t k = 1;
            while (k < node.size() && node[k] == ' ') {
                ++k;
            }
            if (k >= node.size() || node[k] == '#') {
                text += "-";
                if (k < node.size()) {
                    text += " ";
                }
                node.remove_prefix(k);
                col_old += k;
                col_new += 2;
                break;
            }
            text += "- ";
            col_old += k;
            col_new += 2;
            stack.push_back({col_old, col_new});
            node.remove_prefix(k);
        }
        std::string_view value = node;
        std::size_t value_col = col_old;
        const std::size_t colon = key_colon(node);
        if (colon != std::string_view::npos) {
            text += node.substr(0, colon + 1);
            value = node.substr(colon + 1);
            value_col += colon + 1;
            while (!value.empty() && (value[0] == ' ' || value[0] == '\t')) {
                value.remove_prefix(1);
                ++value_col;
            }
            if (!value.empty()) {
                text += ' ';
                text += value;
            }
        } else {
            text += node;
        }
        out.emplace_back(rtrim(text));
        const long shift = static_cast<long>(col_new) - static_cast<long>(col_old);
        Scan st;
        const std::size_t comment = scan(value, st, n, value_col);
        deeper(stack.size() + static_cast<std::size_t>(st.max_flow));
        const std::string_view bare = rtrim(value.substr(0, std::min(comment, value.size())));
        if (st.quote != 0 || st.flow > 0) {
            open = st;
            open.max_flow = st.flow;
            open_shift = shift;
        } else if (block_scalar(bare)) {
            in_block = true;
            block_owner = col_old;
            block_shift = shift;
        } else if (!bare.empty() && !properties_only(bare)) {
            in_plain = true;
            plain_owner = col_old;
            plain_shift = shift;
        }
    }
    if (open.quote != 0) {
        const std::string_view where = open.quote_line < lines.size() ? lines[open.quote_line] : std::string_view();
        result.unclosed = Problem{open.quote_line + 1, at(where, open.quote_column, "").column,
                                  std::string("The ") + (open.quote == '"' ? "double" : "single") +
                                      "-quoted string is not closed"};
    }
    return result;
}

/// What yaml-cpp reads, as events: documents, scalars with their tags and anchors, collections and aliases (never
/// expanded, so a few aliases can't stand for a huge tree). The formatter compares these before and after.
class Events final : public YAML::EventHandler {
public:
    explicit Events(std::size_t limit) : limit_(limit) {}
    std::vector<std::string> list;
    /// yaml-cpp stopped making progress (0.8.0 reads empty documents forever at a lone ',').
    std::optional<YAML::Mark> stuck;

    void OnDocumentStart(const YAML::Mark& mark) override {
        if (documents_++ > 0 && mark.pos == last_document_.pos) {
            stop(mark);
        }
        last_document_ = mark;
        add("D");
    }
    void OnDocumentEnd() override { add("d"); }
    void OnNull(const YAML::Mark&, YAML::anchor_t anchor) override { add("N" + std::to_string(anchor)); }
    void OnAlias(const YAML::Mark&, YAML::anchor_t anchor) override { add("A" + std::to_string(anchor)); }
    void OnScalar(const YAML::Mark& mark, const std::string& tag, YAML::anchor_t anchor,
                  const std::string& value) override {
        last_ = mark;
        add("S" + tag + '\0' + std::to_string(anchor) + '\0' + value);
    }
    void OnSequenceStart(const YAML::Mark& mark, const std::string& tag, YAML::anchor_t anchor,
                         YAML::EmitterStyle::value) override {
        last_ = mark;
        add("Q" + tag + '\0' + std::to_string(anchor));
    }
    void OnSequenceEnd() override { add("q"); }
    void OnMapStart(const YAML::Mark& mark, const std::string& tag, YAML::anchor_t anchor,
                    YAML::EmitterStyle::value) override {
        last_ = mark;
        add("M" + tag + '\0' + std::to_string(anchor));
    }
    void OnMapEnd() override { add("m"); }

    /// Thrown to end a parse that makes no progress.
    struct Stuck {};

private:
    void add(std::string event) {
        if (list.size() >= limit_) {
            stop(last_);
        }
        list.push_back(std::move(event));
    }
    void stop(const YAML::Mark& mark) {
        stuck = mark;
        throw Stuck{};
    }
    std::size_t limit_;
    std::size_t documents_ = 0;
    YAML::Mark last_document_;
    YAML::Mark last_;
};

std::optional<Problem> load(std::string_view s, std::vector<std::string>* events) {
    // YAML allows no control characters but tab and line ends (yaml-cpp reads a NUL as the end of the text)
    for (std::size_t i = 0; i < s.size(); ++i) {
        const auto c = static_cast<unsigned char>(s[i]);
        if ((c < 0x20 && c != '\t' && c != '\n' && c != '\r') || c == 0x7F) {
            return at(s, i, "The " + describe(s, i) + " is not allowed in YAML");
        }
    }
    const Layout l = layout(s, 2);
    if (l.depth > kMaxYamlDepth) {
        return Problem{1, 1, "Nested more than " + std::to_string(kMaxYamlDepth) + " levels deep: not checked"};
    }
    // every event takes at least a character, so more than that means yaml-cpp goes round in circles
    Events handler(4 * s.size() + 64);
    try {
        std::istringstream in{std::string(s)};
        YAML::Parser parser(in);
        while (parser.HandleNextDocument(handler)) {
        }
    } catch (const Events::Stuck&) {
        const std::size_t pos = handler.stuck && handler.stuck->pos >= 0
                                    ? static_cast<std::size_t>(handler.stuck->pos)
                                    : 0;
        return at(s, pos, "Unexpected " + describe(s, pos));
    } catch (const YAML::Exception& e) {
        Problem p;
        if (!e.mark.is_null()) {
            p.line = static_cast<std::size_t>(e.mark.line) + 1;
            p.column = static_cast<std::size_t>(e.mark.column) + 1;
        }
        p.message = e.msg.empty() ? std::string("Invalid YAML") : e.msg;
        p.message[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(p.message[0])));
        return p;
    }
    if (events != nullptr) {
        *events = std::move(handler.list);
    }
    return l.unclosed;
}

Formatted format(std::string_view s, bool ended, bool bom) {
    std::vector<std::string> before;
    if (auto p = load(s, &before)) {
        Formatted f;
        f.problem = p;
        return f;
    }
    const Layout l = layout(s, indent_of(Kind::Yaml, s).size());
    if (l.cannot) {
        return refused(*l.cannot);
    }
    std::string result;
    for (std::size_t k = 0; k < l.lines.size(); ++k) {
        if (k > 0) {
            result += '\n';
        }
        result += l.lines[k];
    }
    result = line_end(std::move(result), ended);
    std::vector<std::string> after;
    if (load(result, &after) || before != after) {
        return refused(kChanged);
    }
    return done(std::move(result), ended, bom);
}

}  // namespace yaml

// ---------------------------------------------------------------- properties

namespace props {

bool space(char c) {
    return c == ' ' || c == '\t' || c == '\f';
}

std::string_view ltrim(std::string_view s) {
    while (!s.empty() && space(s.front())) {
        s.remove_prefix(1);
    }
    return s;
}

/// A line ends in an odd number of backslashes: the next one goes on with it.
bool continues(std::string_view line) {
    std::size_t n = 0;
    while (n < line.size() && line[line.size() - 1 - n] == '\\') {
        ++n;
    }
    return n % 2 == 1;
}

bool comment_or_blank(std::string_view line) {
    const std::string_view t = ltrim(line);
    return t.empty() || t[0] == '#' || t[0] == '!';
}

/// The logical lines: [first, last] physical line indexes.
std::vector<std::pair<std::size_t, std::size_t>> logical(const std::vector<std::string_view>& lines) {
    std::vector<std::pair<std::size_t, std::size_t>> out;
    for (std::size_t i = 0; i < lines.size(); ++i) {
        const std::size_t first = i;
        if (!comment_or_blank(lines[i])) {
            while (continues(lines[i]) && i + 1 < lines.size()) {
                ++i;
            }
        }
        out.emplace_back(first, i);
    }
    return out;
}

std::optional<Problem> check(std::string_view s, bool duplicates) {
    if (auto bad = bad_utf8(s)) {
        return at(s, *bad, "This isn't valid UTF-8 text");
    }
    const auto lines = split(s);
    std::map<std::string, std::size_t> seen;
    for (const auto& [first, last] : logical(lines)) {
        if (comment_or_blank(lines[first])) {
            continue;
        }
        // malformed \uXXXX escapes, where they are
        for (std::size_t n = first; n <= last; ++n) {
            const std::string_view line = lines[n];
            for (std::size_t i = 0; i < line.size(); ++i) {
                if (line[i] != '\\') {
                    continue;
                }
                if (i + 1 < line.size() && line[i + 1] == 'u') {
                    for (std::size_t k = 2; k < 6; ++k) {
                        if (i + k >= line.size() || !is_hex(line[i + k])) {
                            return Problem{n + 1, at(line, i, "").column, "Malformed \\uXXXX escape"};
                        }
                    }
                }
                ++i;
            }
        }
        std::string entry;
        for (std::size_t n = first; n <= last; ++n) {
            entry += lines[n];
            entry += '\n';
        }
        const properties::Parsed parsed = properties::parse(entry);
        if (!parsed.ok()) {
            return Problem{first + 1, 1, parsed.error};
        }
        if (duplicates && !parsed.entries.empty()) {
            const std::string& key = parsed.entries.begin()->first;
            const auto [it, added] = seen.emplace(key, first + 1);
            if (!added) {
                return Problem{first + 1, 1,
                               "The key \"" + key + "\" is given twice (first on line " + std::to_string(it->second) +
                                   "); the later value wins"};
            }
        }
    }
    return std::nullopt;
}

Formatted format(std::string_view s, bool ended, bool bom) {
    if (auto p = check(s, false)) {
        Formatted f;
        f.problem = p;
        return f;
    }
    const std::string unit = indent_of(Kind::Properties, s);
    const auto lines = split(s);
    std::vector<std::string> out;
    for (const auto& [first, last] : logical(lines)) {
        const std::string_view head = ltrim(lines[first]);
        if (head.empty()) {
            out.emplace_back();
            continue;
        }
        if (head[0] == '#' || head[0] == '!') {
            out.emplace_back(rtrim(head));
            continue;
        }
        // the key ends at the first '=', ':' or space that isn't escaped
        std::size_t k = 0;
        while (k < head.size() && head[k] != '=' && head[k] != ':' && !space(head[k])) {
            k += head[k] == '\\' ? 2 : 1;
        }
        std::string line;
        if (k > head.size() || (k == head.size() && last > first)) {
            line = head;  // the key goes on on the next line: left as it is
        } else {
            const std::string_view key = head.substr(0, k);
            std::size_t j = k;
            while (j < head.size() && space(head[j])) {
                ++j;
            }
            if (j < head.size() && (head[j] == '=' || head[j] == ':')) {
                ++j;
            }
            while (j < head.size() && space(head[j])) {
                ++j;
            }
            const std::string_view value = head.substr(j);
            line = key.empty() ? "=" : std::string(key) + " =";
            if (!value.empty()) {
                line += ' ';
                line += value;
            }
        }
        out.push_back(line);
        for (std::size_t n = first + 1; n <= last; ++n) {
            out.push_back(unit + std::string(ltrim(lines[n])));
        }
    }
    std::string result;
    for (std::size_t k = 0; k < out.size(); ++k) {
        if (k > 0) {
            result += '\n';
        }
        result += out[k];
    }
    result = line_end(std::move(result), ended);
    const properties::Parsed was = properties::parse(s);
    const properties::Parsed now = properties::parse(result);
    if (!was.ok() || !now.ok() || was.entries != now.entries) {
        return refused(kChanged);
    }
    return done(std::move(result), ended, bom);
}

}  // namespace props

}  // namespace

std::optional<Kind> kind_for(std::string_view file_name) {
    const std::string name = text::to_lower(file_name);
    const std::size_t dot = name.rfind('.');
    if (dot == std::string::npos) {
        return std::nullopt;
    }
    const std::string_view ext = std::string_view(name).substr(dot + 1);
    static const std::set<std::string_view> kJson{"json", "geojson", "webmanifest", "har"};
    static const std::set<std::string_view> kXml{"xml",    "xsd",   "xsl",    "xslt",  "xhtml",  "pom",   "csproj",
                                                 "vbproj", "fsproj", "props", "targets", "nuspec", "resx", "plist",
                                                 "xaml",   "wsdl",  "fxml",   "kml",   "gpx",    "rss",   "atom",
                                                 "tld",    "jnlp",  "xlf",    "xliff", "ui",     "qrc"};
    if (kJson.contains(ext)) {
        return Kind::Json;
    }
    if (kXml.contains(ext)) {
        return Kind::Xml;
    }
    if (ext == "yaml" || ext == "yml") {
        return Kind::Yaml;
    }
    if (ext == "properties") {
        return Kind::Properties;
    }
    return std::nullopt;
}

const char* name(Kind kind) {
    switch (kind) {
        case Kind::Json:
            return "JSON";
        case Kind::Xml:
            return "XML";
        case Kind::Yaml:
            return "YAML";
        case Kind::Properties:
            return "Properties";
    }
    return "";
}

std::optional<Problem> check(Kind kind, std::string_view text) {
    bool bom = false;
    const std::string s = prepare(text, bom);
    if (kind != Kind::Properties) {
        if (auto bad = bad_utf8(s)) {
            return at(s, *bad, "This isn't valid UTF-8 text");
        }
    }
    switch (kind) {
        case Kind::Json:
            return json::check(s);
        case Kind::Xml:
            return xml::check(s);
        case Kind::Yaml:
            return yaml::load(s, nullptr);
        case Kind::Properties:
            return props::check(s, true);
    }
    return std::nullopt;
}

Formatted format(Kind kind, std::string_view text) {
    bool bom = false;
    const std::string s = prepare(text, bom);
    if (auto bad = bad_utf8(s)) {
        Formatted f;
        f.problem = at(s, *bad, "This isn't valid UTF-8 text");
        return f;
    }
    const bool ended = !s.empty() && s.back() == '\n';
    switch (kind) {
        case Kind::Json:
            return json::format(s, ended, bom);
        case Kind::Xml:
            return xml::format(s, ended, bom);
        case Kind::Yaml:
            return yaml::format(s, ended, bom);
        case Kind::Properties:
            return props::format(s, ended, bom);
    }
    return refused("Unknown kind");
}

std::string indent_of(Kind kind, std::string_view text) {
    const auto lines = split(text);
    if (kind == Kind::Properties) {
        std::map<std::string, std::size_t> counts;
        for (std::size_t i = 0; i + 1 < lines.size(); ++i) {
            if (!props::comment_or_blank(lines[i]) && props::continues(lines[i])) {
                const std::string_view next = lines[i + 1];
                std::size_t k = 0;
                while (k < next.size() && props::space(next[k])) {
                    ++k;
                }
                if (k > 0) {
                    ++counts[std::string(next.substr(0, k))];
                }
            }
        }
        if (counts.empty()) {
            return "    ";
        }
        return std::max_element(counts.begin(), counts.end(),
                                [](const auto& a, const auto& b) { return a.second < b.second; })
            ->first;
    }
    std::size_t tabs = 0;
    std::size_t spaces = 0;
    std::map<std::size_t, std::size_t> steps;
    std::size_t prev_indent = 0;
    std::string_view prev;
    bool have_prev = false;
    for (const std::string_view line : lines) {
        const std::string_view r = rtrim(line);
        if (r.empty() || (kind == Kind::Yaml && r.find_first_not_of(' ') != std::string_view::npos &&
                          r[r.find_first_not_of(' ')] == '#')) {
            continue;
        }
        if (line[0] == '\t') {
            ++tabs;
        } else if (line[0] == ' ') {
            ++spaces;
        }
        const std::size_t in = yaml::indent(line);
        if (have_prev && in > prev_indent) {
            const std::size_t d = in - prev_indent;
            // YAML: only a key's block counts ("- " items put their keys 2 further whatever the step)
            if (kind != Kind::Yaml || rtrim(prev).ends_with(':')) {
                if (d == 2 || d == 3 || d == 4 || d == 8) {
                    ++steps[d];
                }
            }
        }
        prev_indent = in;
        prev = r;
        have_prev = true;
    }
    if (kind != Kind::Yaml && tabs > spaces) {
        return "\t";
    }
    if (steps.empty()) {
        return "  ";
    }
    std::size_t best = 0;
    std::size_t best_count = 0;
    for (const auto& [d, n] : steps) {
        if (n > best_count) {
            best = d;
            best_count = n;
        }
    }
    return std::string(best, ' ');
}

}  // namespace fileem::text_check
