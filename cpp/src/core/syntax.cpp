#include "core/syntax.h"

#include <deque>
#include <string>
#include <unordered_map>
#include <unordered_set>

namespace fileem::syntax {

namespace {

enum class Mode { Code, Yaml, Properties, Toml, Xml };

}  // namespace

struct Language {
    std::string_view name;
    Mode mode = Mode::Code;
    std::vector<std::u16string> line_comments;
    std::u16string block_open, block_close;
    std::u16string quotes;            // string delimiters (on one line, but see the next two)
    bool triple_quotes = false;       // Python's """ and ''' span lines
    bool backtick_multiline = false;  // JavaScript templates and Go raw strings span lines
    bool escapes = true;              // a backslash escapes the next character in strings
    bool char_literals = false;       // ' quotes one character ('x', '\n'): else it is an apostrophe
    bool preprocessor = false;        // C: a line starting with '#'
    bool annotations = false;         // @Name
    bool variables = false;           // $name, ${...}
    bool hash_after_space = false;    // a '#' comment only at the line start or after a space
    bool case_insensitive = false;    // keywords in any case (SQL, CMake)
    bool string_keys = false;         // JSON: a string followed by ':' is a key
    std::unordered_set<std::u16string> keywords, literals;
};

namespace {

// The states a line hands on. Code: in a block comment, a """ or ''' string, a `...` string. Properties: a value
// continued with a backslash. XML: in a comment, in CDATA, inside a tag. TOML adds TOML_OFFSET to its values' state.
constexpr int IN_BLOCK_COMMENT = 1;
constexpr int IN_TRIPLE_DOUBLE = 2;
constexpr int IN_TRIPLE_SINGLE = 3;
constexpr int IN_BACKTICK = 4;
constexpr int CONTINUED = 1;
constexpr int XML_COMMENT = 1;
constexpr int XML_CDATA = 2;
constexpr int XML_TAG = 3;
constexpr int TOML_OFFSET = 10;

constexpr std::size_t npos = std::u16string_view::npos;

std::u16string u16(std::string_view ascii) {
    return {ascii.begin(), ascii.end()};
}

char16_t lower(char16_t c) {
    return c >= u'A' && c <= u'Z' ? static_cast<char16_t>(c - u'A' + u'a') : c;
}

std::u16string lowered(std::u16string_view s) {
    std::u16string out(s);
    for (char16_t& c : out) {
        c = lower(c);
    }
    return out;
}

std::unordered_set<std::u16string> words(std::string_view list, bool fold = false) {
    std::unordered_set<std::u16string> out;
    std::size_t i = 0;
    while (i < list.size()) {
        const std::size_t end = std::min(list.find(' ', i), list.size());
        if (end > i) {
            const std::u16string w = u16(list.substr(i, end - i));
            out.insert(fold ? lowered(w) : w);
        }
        i = end + 1;
    }
    return out;
}

bool is_space(char16_t c) {
    return c == u' ' || c == u'\t';
}

bool is_digit(char16_t c) {
    return c >= u'0' && c <= u'9';
}

bool ident_start(char16_t c) {
    return (c >= u'a' && c <= u'z') || (c >= u'A' && c <= u'Z') || c == u'_' || c >= 0xC0;
}

bool ident_char(char16_t c) {
    return ident_start(c) || is_digit(c);
}

bool starts(std::u16string_view s, std::size_t i, std::u16string_view p) {
    return s.substr(i, p.size()) == p;
}

std::size_t skip_spaces(std::u16string_view s, std::size_t i) {
    while (i < s.size() && is_space(s[i])) {
        ++i;
    }
    return i;
}

std::size_t trimmed_end(std::u16string_view s, std::size_t from, std::size_t end) {
    while (end > from && is_space(s[end - 1])) {
        --end;
    }
    return end;
}

void add(std::vector<Span>& out, std::size_t from, std::size_t to, Kind kind) {
    if (to > from) {
        out.push_back({from, to - from, kind});
    }
}

/// The closing `quote` at or after `from` (backslash escapes skipped), or npos.
std::size_t find_quote(std::u16string_view s, std::size_t from, std::u16string_view quote, bool escapes) {
    for (std::size_t j = from; j < s.size();) {
        if (escapes && s[j] == u'\\') {
            j += 2;
            continue;
        }
        if (starts(s, j, quote)) {
            return j;
        }
        ++j;
    }
    return npos;
}

/// A literal number: an optional sign, then a digit (or '.' and a digit), then digits, letters (hex, suffixes,
/// exponents), dots, underscores, and a sign right after an exponent.
bool is_number(std::u16string_view s) {
    std::size_t i = 0;
    if (i < s.size() && (s[i] == u'+' || s[i] == u'-')) {
        ++i;
    }
    if (i >= s.size() || !(is_digit(s[i]) || (s[i] == u'.' && i + 1 < s.size() && is_digit(s[i + 1])))) {
        return false;
    }
    for (std::size_t j = i; j < s.size(); ++j) {
        const char16_t c = s[j];
        const bool sign = (c == u'+' || c == u'-') && j > 0 && lower(s[j - 1]) == u'e';
        if (!(ident_char(c) || c == u'.' || sign) || c >= 0xC0) {
            return false;
        }
    }
    return true;
}

// ---- programming languages, JSON ----

int scan_code(const Language& l, std::u16string_view line, std::size_t i, int state, std::vector<Span>& out) {
    const std::size_t n = line.size();
    // what the line before left open
    if (state == IN_BLOCK_COMMENT) {
        const std::size_t e = line.find(l.block_close, i);
        if (e == npos) {
            add(out, i, n, Kind::Comment);
            return IN_BLOCK_COMMENT;
        }
        add(out, i, e + l.block_close.size(), Kind::Comment);
        i = e + l.block_close.size();
    } else if (state == IN_TRIPLE_DOUBLE || state == IN_TRIPLE_SINGLE || state == IN_BACKTICK) {
        const std::u16string_view close = state == IN_TRIPLE_DOUBLE   ? u"\"\"\""
                                          : state == IN_TRIPLE_SINGLE ? u"'''"
                                                                      : u"`";
        const std::size_t e = find_quote(line, i, close, l.escapes);
        if (e == npos) {
            add(out, i, n, Kind::String);
            return state;
        }
        add(out, i, e + close.size(), Kind::String);
        i = e + close.size();
    }
    if (l.preprocessor && state == 0) {
        const std::size_t j = skip_spaces(line, 0);
        if (j < n && line[j] == u'#') {
            std::size_t k = skip_spaces(line, j + 1);
            while (k < n && ident_char(line[k])) {
                ++k;
            }
            add(out, j, k, Kind::Meta);
            i = k;
        }
    }
    while (i < n) {
        const char16_t c = line[i];
        if (!l.block_open.empty() && starts(line, i, l.block_open)) {
            const std::size_t e = line.find(l.block_close, i + l.block_open.size());
            if (e == npos) {
                add(out, i, n, Kind::Comment);
                return IN_BLOCK_COMMENT;
            }
            add(out, i, e + l.block_close.size(), Kind::Comment);
            i = e + l.block_close.size();
            continue;
        }
        bool comment = false;
        for (const std::u16string& lc : l.line_comments) {
            if (starts(line, i, lc) && !(lc == u"#" && l.hash_after_space && i > 0 && !is_space(line[i - 1]))) {
                comment = true;
                break;
            }
        }
        if (comment) {
            add(out, i, n, Kind::Comment);
            return 0;
        }
        if (l.triple_quotes && (starts(line, i, u"\"\"\"") || starts(line, i, u"'''"))) {
            const std::u16string_view close = line.substr(i, 3);
            const std::size_t e = find_quote(line, i + 3, close, l.escapes);
            if (e == npos) {
                add(out, i, n, Kind::String);
                return close[0] == u'"' ? IN_TRIPLE_DOUBLE : IN_TRIPLE_SINGLE;
            }
            add(out, i, e + 3, Kind::String);
            i = e + 3;
            continue;
        }
        if (c == u'\'' && l.char_literals) {
            // one character (two UTF-16 units for one beyond the BMP) or an escape: else a lifetime, a generic
            std::size_t e = npos;
            if (i + 1 < n && line[i + 1] == u'\\') {
                e = line.find(u'\'', i + 3);
                e = e != npos && e - i <= 12 ? e : npos;
            } else if (i + 2 < n && line[i + 2] == u'\'') {
                e = i + 2;
            } else if (i + 3 < n && line[i + 3] == u'\'' && line[i + 1] >= 0xD800 && line[i + 1] < 0xDC00) {
                e = i + 3;
            }
            if (e == npos) {
                ++i;
                continue;
            }
            add(out, i, e + 1, Kind::String);
            i = e + 1;
            continue;
        }
        if (l.quotes.find(c) != npos) {
            const std::size_t e = find_quote(line, i + 1, std::u16string_view(&c, 1), l.escapes);
            if (e == npos) {
                if (c == u'`' && l.backtick_multiline) {
                    add(out, i, n, Kind::String);
                    return IN_BACKTICK;
                }
                if (c == u'\'') {
                    ++i;  // an apostrophe, not a string (a Rust lifetime, a word in a shell line)
                    continue;
                }
                add(out, i, n, Kind::String);  // one being typed
                return 0;
            }
            Kind kind = Kind::String;
            if (l.string_keys) {
                const std::size_t j = skip_spaces(line, e + 1);
                if (j < n && line[j] == u':') {
                    kind = Kind::Key;
                }
            }
            add(out, i, e + 1, kind);
            i = e + 1;
            continue;
        }
        if (l.variables && c == u'$' && i + 1 < n) {
            if (line[i + 1] == u'{' || line[i + 1] == u'(') {
                const char16_t close = line[i + 1] == u'{' ? u'}' : u')';
                const std::size_t e = line.find(close, i + 2);
                const std::size_t end = e == npos ? n : e + 1;
                add(out, i, end, Kind::Attribute);
                i = end;
                continue;
            }
            if (ident_start(line[i + 1])) {
                std::size_t j = i + 1;
                while (j < n && ident_char(line[j])) {
                    ++j;
                }
                add(out, i, j, Kind::Attribute);
                i = j;
                continue;
            }
        }
        if (l.annotations && c == u'@' && i + 1 < n && ident_start(line[i + 1])) {
            std::size_t j = i + 1;
            while (j < n && (ident_char(line[j]) || line[j] == u'.' || line[j] == u'-')) {
                ++j;
            }
            add(out, i, j, Kind::Meta);
            i = j;
            continue;
        }
        if ((is_digit(c) || (c == u'.' && i + 1 < n && is_digit(line[i + 1]))) && (i == 0 || !ident_char(line[i - 1]))) {
            const bool hex = c == u'0' && i + 1 < n && lower(line[i + 1]) == u'x';  // its 'e' is a digit
            std::size_t j = i + 1;
            while (j < n && (ident_char(line[j]) || (line[j] == u'.' && j + 1 < n && is_digit(line[j + 1])) ||
                             ((line[j] == u'+' || line[j] == u'-') && lower(line[j - 1]) == u'e' && !hex))) {
                ++j;
            }
            add(out, i, j, Kind::Number);
            i = j;
            continue;
        }
        if (ident_start(c)) {
            std::size_t j = i + 1;
            while (j < n && ident_char(line[j])) {
                ++j;
            }
            const std::u16string word = l.case_insensitive ? lowered(line.substr(i, j - i)) : std::u16string(line.substr(i, j - i));
            if (l.keywords.contains(word)) {
                add(out, i, j, Kind::Keyword);
            } else if (l.literals.contains(word)) {
                add(out, i, j, Kind::Literal);
            }
            i = j;
            continue;
        }
        ++i;
    }
    return 0;
}

// ---- YAML ----

const Language& yaml_flow();

const std::unordered_set<std::u16string>& yaml_literals() {
    static const auto set = words("true false null yes no on off ~", true);
    return set;
}

/// A value after a key or a dash: a quoted or plain scalar, a flow collection, anchors, aliases, tags, a comment.
void yaml_value(std::u16string_view line, std::size_t i, std::vector<Span>& out) {
    const std::size_t n = line.size();
    while (true) {
        i = skip_spaces(line, i);
        if (i >= n) {
            return;
        }
        const char16_t c = line[i];
        if (c == u'#') {
            add(out, i, n, Kind::Comment);
            return;
        }
        if (c == u'&' || c == u'*' || c == u'!') {
            std::size_t j = i + 1;
            while (j < n && !is_space(line[j])) {
                ++j;
            }
            add(out, i, j, Kind::Meta);
            i = j;
            continue;
        }
        if (c == u'[' || c == u'{') {
            scan_code(yaml_flow(), line, i, 0, out);
            return;
        }
        if (c == u'"' || c == u'\'') {
            const std::size_t e = find_quote(line, i + 1, std::u16string_view(&c, 1), c == u'"');
            const std::size_t end = e == npos ? n : e + 1;
            add(out, i, end, Kind::String);
            i = end;
            continue;
        }
        // a plain scalar, up to a comment
        std::size_t end = i;
        while (end < n && !(line[end] == u'#' && is_space(line[end - 1]))) {
            ++end;
        }
        const std::size_t value_end = trimmed_end(line, i, end);
        const std::u16string_view value = line.substr(i, value_end - i);
        add(out, i, value_end,
            yaml_literals().contains(lowered(value)) ? Kind::Literal
            : is_number(value)                       ? Kind::Number
                                                     : Kind::String);
        if (end < n) {
            add(out, end, n, Kind::Comment);
        }
        return;
    }
}

int scan_yaml(std::u16string_view line, std::vector<Span>& out) {
    const std::size_t n = line.size();
    std::size_t i = skip_spaces(line, 0);
    if (i >= n) {
        return 0;
    }
    if (line[i] == u'#') {
        add(out, i, n, Kind::Comment);
        return 0;
    }
    if (i == 0 && (starts(line, 0, u"---") || starts(line, 0, u"...")) && (n == 3 || is_space(line[3]))) {
        add(out, 0, 3, Kind::Meta);
        yaml_value(line, 3, out);
        return 0;
    }
    while (i < n && line[i] == u'-' && (i + 1 == n || is_space(line[i + 1]))) {
        i = skip_spaces(line, i + 1);
    }
    if (i >= n) {
        return 0;
    }
    // a key: quoted, or plain up to ": " (or ':' at the end)
    std::size_t key_end = npos;
    if (line[i] == u'"' || line[i] == u'\'') {
        const std::size_t e = find_quote(line, i + 1, line.substr(i, 1), line[i] == u'"');
        if (e != npos) {
            const std::size_t j = skip_spaces(line, e + 1);
            if (j < n && line[j] == u':') {
                key_end = e + 1;
                add(out, i, key_end, Kind::Key);
                yaml_value(line, j + 1, out);
                return 0;
            }
        }
    } else if (line[i] != u'[' && line[i] != u'{') {
        for (std::size_t j = i; j < n; ++j) {
            if (line[j] == u'#' && j > i && is_space(line[j - 1])) {
                break;
            }
            if (line[j] == u':' && (j + 1 == n || is_space(line[j + 1]))) {
                key_end = j;
                break;
            }
        }
    }
    if (key_end != npos) {
        add(out, i, trimmed_end(line, i, key_end), Kind::Key);
        yaml_value(line, key_end + 1, out);
    } else {
        yaml_value(line, i, out);
    }
    return 0;
}

// ---- properties, INI, TOML ----

const Language& toml_values();

bool ends_continued(std::u16string_view line) {
    std::size_t backslashes = 0;
    for (std::size_t j = line.size(); j > 0 && line[j - 1] == u'\\'; --j) {
        ++backslashes;
    }
    return backslashes % 2 == 1;
}

int scan_properties(std::u16string_view line, int state, bool toml, std::vector<Span>& out) {
    const std::size_t n = line.size();
    if (toml && state >= TOML_OFFSET) {
        const int s = scan_code(toml_values(), line, 0, state - TOML_OFFSET, out);
        return s == 0 ? 0 : s + TOML_OFFSET;
    }
    if (state == CONTINUED) {
        add(out, skip_spaces(line, 0), n, Kind::String);
        return ends_continued(line) ? CONTINUED : 0;
    }
    const std::size_t i = skip_spaces(line, 0);
    if (i >= n) {
        return 0;
    }
    const char16_t c = line[i];
    if (c == u'#' || c == u';' || (c == u'!' && !toml)) {
        add(out, i, n, Kind::Comment);
        return 0;
    }
    if (c == u'[') {
        std::size_t end = line.find(u']', i);
        while (end != npos && end + 1 < n && line[end + 1] == u']') {
            ++end;  // TOML's [[array of tables]]
        }
        end = end == npos ? trimmed_end(line, i, n) : end + 1;
        add(out, i, end, Kind::Section);
        const std::size_t rest = skip_spaces(line, end);
        if (rest < n && (line[rest] == u'#' || line[rest] == u';')) {
            add(out, rest, n, Kind::Comment);
        }
        return 0;
    }
    std::size_t sep = npos;
    for (std::size_t j = i; j < n; ++j) {
        if (line[j] == u'\\' && !toml) {
            ++j;
            continue;
        }
        if (line[j] == u'=' || (line[j] == u':' && !toml)) {
            sep = j;
            break;
        }
    }
    if (sep == npos) {
        return 0;
    }
    add(out, i, trimmed_end(line, i, sep), Kind::Key);
    const std::size_t v = skip_spaces(line, sep + 1);
    if (toml) {
        const int s = scan_code(toml_values(), line, v, 0, out);
        return s == 0 ? 0 : s + TOML_OFFSET;
    }
    const std::size_t end = trimmed_end(line, v, n);
    const std::u16string_view value = line.substr(v, end - v);
    static const auto literals = words("true false yes no on off null none", true);
    add(out, v, end,
        literals.contains(lowered(value)) ? Kind::Literal
        : is_number(value)                ? Kind::Number
                                          : Kind::String);
    return ends_continued(line) ? CONTINUED : 0;
}

// ---- XML, HTML ----

bool xml_name_char(char16_t c) {
    return ident_char(c) || c == u'-' || c == u':' || c == u'.';
}

int scan_xml(std::u16string_view line, int state, std::vector<Span>& out) {
    const std::size_t n = line.size();
    std::size_t i = 0;
    while (true) {
        if (state == XML_COMMENT || state == XML_CDATA) {
            const std::u16string_view close = state == XML_COMMENT ? u"-->" : u"]]>";
            const std::size_t e = line.find(close, i);
            const Kind kind = state == XML_COMMENT ? Kind::Comment : Kind::String;
            if (e == npos) {
                add(out, i, n, kind);
                return state;
            }
            add(out, i, e + close.size(), kind);
            i = e + close.size();
            state = 0;
            continue;
        }
        if (state == XML_TAG) {
            while (i < n && state == XML_TAG) {
                const char16_t c = line[i];
                if (c == u'>') {
                    add(out, i, i + 1, Kind::Tag);
                    ++i;
                    state = 0;
                } else if ((c == u'/' || c == u'?') && i + 1 < n && line[i + 1] == u'>') {
                    add(out, i, i + 2, c == u'?' ? Kind::Meta : Kind::Tag);
                    i += 2;
                    state = 0;
                } else if (c == u'"' || c == u'\'') {
                    const std::size_t e = line.find(c, i + 1);
                    const std::size_t end = e == npos ? n : e + 1;
                    add(out, i, end, Kind::String);
                    i = end;
                } else if (ident_start(c)) {
                    std::size_t j = i + 1;
                    while (j < n && xml_name_char(line[j])) {
                        ++j;
                    }
                    add(out, i, j, Kind::Attribute);
                    i = j;
                } else {
                    ++i;
                }
            }
            if (state == XML_TAG) {
                return XML_TAG;  // the tag goes on on the next line
            }
            continue;
        }
        // text: the next markup
        const std::size_t j = line.find_first_of(u"<&", i);
        if (j == npos) {
            return 0;
        }
        if (line[j] == u'&') {
            const std::size_t e = line.find(u';', j);
            if (e != npos && e - j <= 12) {
                add(out, j, e + 1, Kind::Literal);
                i = e + 1;
            } else {
                i = j + 1;
            }
            continue;
        }
        if (starts(line, j, u"<!--")) {
            const std::size_t e = line.find(u"-->", j + 4);
            if (e == npos) {
                add(out, j, n, Kind::Comment);
                return XML_COMMENT;
            }
            add(out, j, e + 3, Kind::Comment);
            i = e + 3;
            state = 0;
            continue;
        }
        if (starts(line, j, u"<![CDATA[")) {
            add(out, j, j + 9, Kind::Meta);
            i = j + 9;
            state = XML_CDATA;
            continue;
        }
        if (starts(line, j, u"<!")) {
            const std::size_t e = line.find(u'>', j);
            const std::size_t end = e == npos ? n : e + 1;
            add(out, j, end, Kind::Meta);
            i = end;
            continue;
        }
        std::size_t k = j + 1;
        const bool declaration = k < n && line[k] == u'?';
        if (k < n && (line[k] == u'/' || declaration)) {
            ++k;
        }
        if (k < n && ident_start(line[k])) {
            while (k < n && xml_name_char(line[k])) {
                ++k;
            }
            add(out, j, k, declaration ? Kind::Meta : Kind::Tag);
            i = k;
            state = XML_TAG;
            continue;
        }
        i = j + 1;
    }
}

// ---- the languages ----

Language code(std::string_view name, std::string_view keywords, std::string_view literals, bool fold = false) {
    Language l;
    l.name = name;
    l.case_insensitive = fold;
    l.keywords = words(keywords, fold);
    l.literals = words(literals, fold);
    l.quotes = u"\"'";
    return l;
}

Language c_like(std::string_view name, std::string_view keywords, std::string_view literals, bool fold = false) {
    Language l = code(name, keywords, literals, fold);
    l.line_comments = {u"//"};
    l.block_open = u"/*";
    l.block_close = u"*/";
    return l;
}

constexpr std::string_view C_KEYWORDS =
    "alignas alignof auto bool break case catch char char8_t char16_t char32_t class co_await co_return co_yield "
    "concept const consteval constexpr constinit const_cast continue decltype default delete do double "
    "dynamic_cast else enum explicit export extern final float for friend goto if inline int long mutable namespace "
    "new noexcept operator override private protected public register reinterpret_cast requires return short signed "
    "sizeof static static_assert static_cast struct switch template this thread_local throw try typedef typeid "
    "typename union unsigned using virtual void volatile wchar_t while";
constexpr std::string_view JAVA_KEYWORDS =
    "abstract assert boolean break byte case catch char class const continue default do double else enum extends "
    "final finally float for goto if implements import instanceof int interface long native new non-sealed package "
    "permits private protected public record return sealed short static strictfp super switch synchronized this "
    "throw throws transient try var void volatile while yield";
constexpr std::string_view JS_KEYWORDS =
    "as async await break case catch class const continue debugger default delete do else export extends finally "
    "for from function get if import in instanceof let new of return set static super switch this throw try typeof "
    "var void while with yield";
constexpr std::string_view TS_KEYWORDS =
    " abstract any declare enum implements interface keyof namespace never private protected public readonly "
    "satisfies type unknown";

/// An ASCII word (the tables' extensions and names) as a std::string, each char16_t narrowed on purpose.
std::string ascii(const std::u16string& w) {
    std::string out;
    out.reserve(w.size());
    for (const char16_t c : w) {
        out += static_cast<char>(c);
    }
    return out;
}

struct Table {
    std::deque<Language> all;  // stable addresses
    std::unordered_map<std::string, const Language*> by_extension;
    std::unordered_map<std::string, const Language*> by_name;

    const Language* put(Language l, std::string_view extensions, std::string_view names = {}) {
        all.push_back(std::move(l));
        const Language* p = &all.back();
        for (const auto& w : words(extensions)) {
            by_extension.emplace(ascii(w), p);
        }
        for (const auto& w : words(names, true)) {
            by_name.emplace(ascii(w), p);
        }
        return p;
    }
};

const Table& table() {
    static const Table cached = [] {
        Table t;
        Language c = c_like("C++", C_KEYWORDS, "true false nullptr NULL");
        c.preprocessor = true;
        c.char_literals = true;
        t.put(c, "c h cpp cc cxx c++ hpp hh hxx h++ ipp inl ino m mm cu");
        Language java = c_like("Java", JAVA_KEYWORDS, "true false null");
        java.annotations = true;
        java.char_literals = true;
        t.put(java, "java");
        Language groovy = c_like("Groovy", std::string(JAVA_KEYWORDS) + " def in as trait", "true false null");
        groovy.annotations = true;
        groovy.variables = true;
        t.put(groovy, "groovy gradle gvy");
        Language kotlin = c_like("Kotlin",
                                 "abstract annotation as break by catch class companion const constructor continue "
                                 "crossinline data do else enum external final finally for fun get if import in infix "
                                 "init inline inner interface internal is lateinit noinline object open operator out "
                                 "override package private protected public reified return sealed set super suspend "
                                 "this throw try typealias val value var vararg when where while",
                                 "true false null");
        kotlin.annotations = true;
        kotlin.char_literals = true;
        t.put(kotlin, "kt kts");
        Language scala = c_like("Scala",
                                "abstract case catch class def do else enum extends final finally for given if "
                                "implicit import lazy match new object override package private protected return "
                                "sealed super then this throw trait try type using val var while with yield",
                                "true false null");
        scala.annotations = true;
        scala.char_literals = true;
        t.put(scala, "scala sc sbt");
        Language cs = c_like("C#",
                             "abstract as async await base bool break byte case catch char checked class const "
                             "continue decimal default delegate do double dynamic else enum event explicit extern "
                             "finally fixed float for foreach get goto if implicit in init int interface internal is "
                             "lock long namespace new object operator out override params private protected public "
                             "readonly record ref return sbyte sealed set short sizeof stackalloc static string "
                             "struct switch this throw try typeof uint ulong unchecked unsafe ushort using var virtual "
                             "void volatile when where while yield",
                             "true false null");
        cs.preprocessor = true;
        cs.char_literals = true;
        t.put(cs, "cs csx");
        Language js = c_like("JavaScript", JS_KEYWORDS, "true false null undefined NaN Infinity");
        js.quotes = u"\"'`";
        js.backtick_multiline = true;
        t.put(js, "js mjs cjs jsx");
        Language ts = c_like("TypeScript", std::string(JS_KEYWORDS) + std::string(TS_KEYWORDS),
                             "true false null undefined NaN Infinity");
        ts.quotes = u"\"'`";
        ts.backtick_multiline = true;
        ts.annotations = true;
        t.put(ts, "ts mts cts tsx");
        Language go = c_like("Go",
                             "break case chan const continue default defer else fallthrough for func go goto if "
                             "import interface map package range return select struct switch type var",
                             "true false nil iota");
        go.quotes = u"\"'`";
        go.backtick_multiline = true;
        go.char_literals = true;
        t.put(go, "go");
        Language rust = c_like("Rust",
                               "as async await break const continue crate dyn else enum extern fn for if impl in "
                               "let loop match mod move mut pub ref return self Self static struct super trait type "
                               "union unsafe use where while",
                               "true false None Some Ok Err");
        rust.char_literals = true;
        t.put(rust, "rs");
        Language swift = c_like("Swift",
                                "actor as associatedtype async await break case catch class continue default defer "
                                "deinit do else enum extension fallthrough fileprivate for func guard if import in "
                                "init inout internal is let mutating open operator override private protocol public "
                                "repeat rethrows return self Self static struct subscript super switch throw throws "
                                "try typealias var where while",
                                "true false nil");
        swift.annotations = true;
        t.put(swift, "swift");
        Language dart = c_like("Dart",
                               "abstract as assert async await break case catch class const continue default "
                               "deferred do dynamic else enum export extends extension external factory final "
                               "finally for get if implements import in interface is late library mixin new "
                               "operator part required rethrow return set static super switch sync this throw try "
                               "typedef var void while with yield",
                               "true false null");
        dart.annotations = true;
        t.put(dart, "dart");
        Language php = c_like("PHP",
                              "abstract and array as break callable case catch class clone const continue declare "
                              "default do echo else elseif empty enddeclare endfor endforeach endif endswitch "
                              "endwhile enum extends final finally fn for foreach function global goto if implements "
                              "include include_once instanceof insteadof interface isset list match namespace new or "
                              "print private protected public readonly require require_once return static switch "
                              "throw trait try unset use var while xor yield",
                              "true false null", true);
        php.line_comments = {u"//", u"#"};
        php.variables = true;
        t.put(php, "php phtml");
        Language css = c_like("CSS", "", "");
        css.line_comments = {};
        css.annotations = true;
        t.put(css, "css");
        Language scss = c_like("SCSS", "", "");
        scss.annotations = true;
        scss.variables = true;
        t.put(scss, "scss less sass");

        Language py = code("Python",
                           "and as assert async await break case class continue def del elif else except finally "
                           "for from global if import in is lambda match nonlocal not or pass raise return try "
                           "while with yield",
                           "True False None self cls");
        py.line_comments = {u"#"};
        py.triple_quotes = true;
        py.annotations = true;  // decorators
        t.put(py, "py pyw pyi");
        Language rb = code("Ruby",
                           "alias and begin break case class def defined do else elsif end ensure for if in module "
                           "next not or redo rescue retry return super then undef unless until when while yield "
                           "require require_relative attr_accessor attr_reader attr_writer",
                           "true false nil self");
        rb.line_comments = {u"#"};
        rb.quotes = u"\"'`";
        t.put(rb, "rb rake gemspec", "Rakefile Gemfile");
        Language lua = code("Lua",
                            "and break do else elseif end for function goto if in local not or repeat return then "
                            "until while",
                            "true false nil");
        lua.line_comments = {u"--"};
        lua.block_open = u"--[[";
        lua.block_close = u"]]";
        t.put(lua, "lua");
        Language sh = code("Shell",
                           "if then else elif fi for while until do done case esac function in select return local "
                           "export readonly declare typeset break continue shift exit source alias unset trap eval "
                           "exec",
                           "true false");
        sh.line_comments = {u"#"};
        sh.hash_after_space = true;
        sh.variables = true;
        t.put(sh, "sh bash zsh ksh fish command",
              ".bashrc .bash_profile .bash_aliases .bash_logout .zshrc .zprofile .zshenv .profile PKGBUILD");
        Language ps = code("PowerShell",
                           "begin break catch class continue data do dynamicparam else elseif end enum exit filter "
                           "finally for foreach from function if in param process return switch throw trap try "
                           "until using while",
                           "", true);  // $true and the like are variables
        ps.line_comments = {u"#"};
        ps.block_open = u"<#";
        ps.block_close = u"#>";
        ps.variables = true;
        ps.escapes = false;  // PowerShell escapes with `
        t.put(ps, "ps1 psm1 psd1");
        Language bat = code("Batch",
                            "call cd chdir cls copy del dir echo else endlocal errorlevel exist exit for goto if in "
                            "md mkdir move not pause popd pushd rd rem ren rmdir set setlocal shift start title "
                            "defined do equ neq lss leq gtr geq",
                            "on off", true);
        bat.line_comments = {u"::"};
        bat.quotes = u"\"";
        bat.escapes = false;
        t.put(bat, "bat cmd");
        Language sql = code("SQL",
                            "add all alter and as asc begin between by case check column commit constraint create "
                            "cross database default delete desc distinct drop else end exists foreign from full "
                            "function grant group having if in index inner insert intersect into is join key left "
                            "like limit not of offset on or order outer primary procedure references replace "
                            "returning revoke right rollback schema select set table then transaction trigger "
                            "truncate union unique update using values view when where with",
                            "null true false", true);
        sql.line_comments = {u"--"};
        sql.block_open = u"/*";
        sql.block_close = u"*/";
        sql.escapes = false;  // quotes are doubled
        t.put(sql, "sql ddl");
        Language cmake = code("CMake",
                              "if elseif else endif foreach endforeach while endwhile function endfunction macro "
                              "endmacro return break continue set unset option project add_executable add_library "
                              "add_subdirectory add_test add_custom_command add_custom_target "
                              "target_link_libraries target_include_directories target_compile_definitions "
                              "target_compile_options target_sources find_package include message install list "
                              "string file configure_file cmake_minimum_required",
                              "on off true false yes no", true);
        cmake.line_comments = {u"#"};
        cmake.quotes = u"\"";
        cmake.variables = true;
        t.put(cmake, "cmake", "CMakeLists.txt");
        Language make = code("Makefile",
                             "ifeq ifneq ifdef ifndef else endif include -include define endef export unexport "
                             "override vpath",
                             "");
        make.line_comments = {u"#"};
        make.quotes = u"";
        make.variables = true;
        t.put(make, "mk mak", "Makefile GNUmakefile makefile");
        Language docker = code("Dockerfile",
                               "from run cmd label expose env add copy entrypoint volume user workdir arg onbuild "
                               "stopsignal healthcheck shell maintainer as",
                               "", true);
        docker.line_comments = {u"#"};
        docker.hash_after_space = true;
        docker.variables = true;
        t.put(docker, "dockerfile containerfile", "Dockerfile Containerfile");
        Language hash = code("Comments", "", "");  // lists with # comments only
        hash.line_comments = {u"#"};
        hash.quotes = u"";
        t.put(hash, "gitignore dockerignore gitattributes",
              ".gitignore .dockerignore .gitattributes .npmignore .hgignore CODEOWNERS");

        Language json = code("JSON", "", "true false null");
        json.line_comments = {u"//"};  // JSON with comments
        json.block_open = u"/*";
        json.block_close = u"*/";
        json.quotes = u"\"";
        json.string_keys = true;
        t.put(json, "json jsonc json5 geojson webmanifest har ipynb babelrc eslintrc",
              ".babelrc .eslintrc .prettierrc composer.lock");

        Language yaml;
        yaml.name = "YAML";
        yaml.mode = Mode::Yaml;
        t.put(yaml, "yaml yml", ".clang-format .clang-tidy .gitlab-ci.yml");
        Language props;
        props.name = "Properties";
        props.mode = Mode::Properties;
        t.put(props, "properties ini cfg conf cnf inf desktop service socket timer mount target path reg env editorconfig gitconfig",
              ".env .editorconfig .gitconfig .npmrc .gitmodules .flake8 .pylintrc");
        Language toml;
        toml.name = "TOML";
        toml.mode = Mode::Toml;
        t.put(toml, "toml", "Cargo.lock Pipfile");
        Language xml;
        xml.name = "XML";
        xml.mode = Mode::Xml;
        t.put(xml,
              "xml xsd xsl xslt svg html htm xhtml plist ui qrc csproj vbproj fsproj vcxproj props targets "
              "resx xaml axaml fxml wsdl kml gpx rss atom nuspec config manifest storyboard xib iml jsp vue "
              "aspx ascx asax ashx asmx asp master cshtml vbhtml razor");
        return t;
    }();
    return cached;
}

const Language& yaml_flow() {
    static const Language l = [] {
        Language f = code("YAML", "", "true false null yes no on off ~", true);
        f.line_comments = {u"#"};
        f.hash_after_space = true;
        return f;
    }();
    return l;
}

const Language& toml_values() {
    static const Language l = [] {
        Language v = code("TOML", "", "true false inf nan");
        v.line_comments = {u"#"};
        v.triple_quotes = true;
        return v;
    }();
    return l;
}

std::string lower_ascii(std::string_view s) {
    std::string out(s);
    for (char& c : out) {
        if (c >= 'A' && c <= 'Z') {
            c = static_cast<char>(c - 'A' + 'a');
        }
    }
    return out;
}

}  // namespace

const Language* language_for(std::string_view file_name) {
    const Table& t = table();
    const std::string name = lower_ascii(file_name);
    if (const auto it = t.by_name.find(name); it != t.by_name.end()) {
        return it->second;
    }
    if (name.starts_with("dockerfile.") || name.starts_with("containerfile.")) {
        return t.by_name.at("dockerfile");
    }
    if (name.starts_with(".env.")) {
        return t.by_name.at(".env");  // .env.local, .env.production
    }
    const std::size_t dot = name.rfind('.');
    if (dot == std::string::npos || dot + 1 == name.size()) {
        return nullptr;
    }
    // "settings.json.bak" and the like are not shown coloured; "pom.xml" is
    const auto it = t.by_extension.find(name.substr(dot + 1));
    return it == t.by_extension.end() ? nullptr : it->second;
}

std::string_view name(const Language& language) {
    return language.name;
}

int highlight(const Language& language, std::u16string_view line, int state, std::vector<Span>& out) {
    switch (language.mode) {
        case Mode::Code:
            return scan_code(language, line, 0, state, out);
        case Mode::Yaml:
            return scan_yaml(line, out);
        case Mode::Properties:
            return scan_properties(line, state, false, out);
        case Mode::Toml:
            return scan_properties(line, state, true, out);
        case Mode::Xml:
            return scan_xml(line, state, out);
    }
    return 0;
}

}  // namespace fileem::syntax
