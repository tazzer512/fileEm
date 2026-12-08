#pragma once
// A small XML pull reader for Office Open XML parts (Word, PowerPoint, Excel) and the helpers the readers share (C++
// only): elements, attributes and text, entities decoded on request; no DTDs, no namespaces beyond dropping prefixes.
// Toolkit-free and bounded by the input (no recursion).

#include <algorithm>
#include <charconv>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace fileem::office_xml {

struct Token {
    enum class Type { Open, Close, Text, End } type = Type::End;
    std::string_view name;   // the local name (after any "w:" prefix)
    std::string_view attrs;  // the raw attributes of an opening tag
    bool empty = false;      // <x/>: no Close follows
    std::string_view text;   // raw text (entities not yet decoded)
};

inline std::string_view local(std::string_view qname) {
    const std::size_t colon = qname.find(':');
    return colon == std::string_view::npos ? qname : qname.substr(colon + 1);
}

class Reader {
public:
    explicit Reader(std::string_view xml) : s_(xml) {}

    Token next() {
        while (pos_ < s_.size()) {
            if (s_[pos_] != '<') {
                const std::size_t end = std::min(s_.find('<', pos_), s_.size());
                Token t{Token::Type::Text, {}, {}, false, s_.substr(pos_, end - pos_)};
                pos_ = end;
                return t;
            }
            if (s_.compare(pos_, 4, "<!--") == 0) {
                skip_past("-->");
                continue;
            }
            if (s_.compare(pos_, 9, "<![CDATA[") == 0) {
                const std::size_t from = pos_ + 9;
                const std::size_t end = std::min(s_.find("]]>", from), s_.size());
                pos_ = std::min(end + 3, s_.size());
                return {Token::Type::Text, {}, {}, false, s_.substr(from, end - from)};  // (entities are none)
            }
            if (s_.compare(pos_, 2, "<?") == 0 || s_.compare(pos_, 2, "<!") == 0) {
                skip_past(">");
                continue;
            }
            // a tag: find its '>' outside quoted attribute values
            std::size_t i = pos_ + 1;
            char quote = 0;
            while (i < s_.size() && (quote != 0 || s_[i] != '>')) {
                if (quote != 0) {
                    quote = s_[i] == quote ? 0 : quote;
                } else if (s_[i] == '"' || s_[i] == '\'') {
                    quote = s_[i];
                }
                ++i;
            }
            if (i >= s_.size()) {
                pos_ = s_.size();
                break;
            }
            std::string_view inner = s_.substr(pos_ + 1, i - pos_ - 1);
            pos_ = i + 1;
            Token t;
            if (!inner.empty() && inner.front() == '/') {
                t.type = Token::Type::Close;
                inner.remove_prefix(1);
            } else {
                t.type = Token::Type::Open;
                if (!inner.empty() && inner.back() == '/') {
                    t.empty = true;
                    inner.remove_suffix(1);
                }
            }
            const std::size_t name_end = std::min(inner.find_first_of(" \t\r\n"), inner.size());
            t.name = local(inner.substr(0, name_end));
            t.attrs = inner.substr(name_end);
            return t;
        }
        return {};
    }

private:
    void skip_past(std::string_view end) {
        const std::size_t e = s_.find(end, pos_);
        pos_ = e == std::string_view::npos ? s_.size() : e + end.size();
    }

    std::string_view s_;
    std::size_t pos_ = 0;
};

inline void append_utf8(std::string& out, std::uint32_t cp) {
    if (cp == 0 || cp > 0x10FFFF || (cp >= 0xD800 && cp < 0xE000)) {
        return;
    }
    if (cp < 0x80) {
        out += static_cast<char>(cp);
    } else if (cp < 0x800) {
        out += static_cast<char>(0xC0 | (cp >> 6));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
        out += static_cast<char>(0xE0 | (cp >> 12));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else {
        out += static_cast<char>(0xF0 | (cp >> 18));
        out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    }
}

/// XML text with its entities decoded.
inline std::string decode(std::string_view raw) {
    std::string out;
    out.reserve(raw.size());
    for (std::size_t i = 0; i < raw.size(); ++i) {
        if (raw[i] != '&') {
            out += raw[i];
            continue;
        }
        const std::size_t semi = raw.find(';', i);
        if (semi == std::string_view::npos || semi - i > 10) {
            out += '&';
            continue;
        }
        const std::string_view e = raw.substr(i + 1, semi - i - 1);
        if (e == "lt") {
            out += '<';
        } else if (e == "gt") {
            out += '>';
        } else if (e == "amp") {
            out += '&';
        } else if (e == "quot") {
            out += '"';
        } else if (e == "apos") {
            out += '\'';
        } else if (!e.empty() && e[0] == '#') {
            std::uint32_t cp = 0;
            const bool hex = e.size() > 1 && (e[1] == 'x' || e[1] == 'X');
            const std::string_view digits = e.substr(hex ? 2 : 1);
            const auto r = std::from_chars(digits.data(), digits.data() + digits.size(), cp, hex ? 16 : 10);
            if (r.ec == std::errc() && r.ptr == digits.data() + digits.size()) {
                append_utf8(out, cp);
            }
        } else {
            out.append(raw.substr(i, semi - i + 1));
        }
        i = semi;
    }
    return out;
}

/// An attribute's decoded value by its local name ("val" finds w:val), nullopt when absent.
inline std::optional<std::string> attr(std::string_view attrs, std::string_view name) {
    std::size_t i = 0;
    while (i < attrs.size()) {
        while (i < attrs.size() && (attrs[i] == ' ' || attrs[i] == '\t' || attrs[i] == '\r' || attrs[i] == '\n')) {
            ++i;
        }
        const std::size_t eq = attrs.find('=', i);
        if (eq == std::string_view::npos) {
            return std::nullopt;
        }
        std::string_view key = attrs.substr(i, eq - i);
        while (!key.empty() && (key.back() == ' ' || key.back() == '\t')) {
            key.remove_suffix(1);
        }
        std::size_t q = eq + 1;
        while (q < attrs.size() && attrs[q] != '"' && attrs[q] != '\'') {
            ++q;
        }
        if (q >= attrs.size()) {
            return std::nullopt;
        }
        const std::size_t close = attrs.find(attrs[q], q + 1);
        if (close == std::string_view::npos) {
            return std::nullopt;
        }
        if (local(key) == name) {
            return decode(attrs.substr(q + 1, close - q - 1));
        }
        i = close + 1;
    }
    return std::nullopt;
}

/// A toggle property (<w:b/>, <w:b w:val="0"/>) is on unless its value says off.
inline bool toggle_on(std::string_view attrs) {
    const auto v = attr(attrs, "val");
    return !v || !(*v == "0" || *v == "false" || *v == "off" || *v == "none");
}

inline std::string lower(std::string s) {
    for (char& c : s) {
        if (c >= 'A' && c <= 'Z') {
            c = static_cast<char>(c - 'A' + 'a');
        }
    }
    return s;
}

inline std::string as_string(const std::optional<std::vector<std::uint8_t>>& bytes) {
    return bytes ? std::string(bytes->begin(), bytes->end()) : std::string();
}

/// Text for HTML: <, >, & and " escaped, a tab as four spaces.
inline void escape_html(std::string& out, std::string_view text) {
    for (const char c : text) {
        switch (c) {
            case '<':
                out += "&lt;";
                break;
            case '>':
                out += "&gt;";
                break;
            case '&':
                out += "&amp;";
                break;
            case '"':
                out += "&quot;";
                break;
            case '\t':
                out += "&nbsp;&nbsp;&nbsp;&nbsp;";
                break;
            default:
                out += c;
        }
    }
}

}  // namespace fileem::office_xml
