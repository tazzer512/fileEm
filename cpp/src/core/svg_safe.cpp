#include "core/svg_safe.h"

#include <algorithm>
#include <cstdint>
#include <unordered_map>
#include <vector>

#include "core/office_xml.h"

namespace fileem::svg_safe {

namespace {

using office_xml::Reader;
using office_xml::Token;

constexpr std::string_view kSpace = " \t\r\n";

/// Entities of its own may stand for text, never for elements or more entities.
bool plain_entities(std::string_view s) {
    for (std::size_t at = s.find("<!ENTITY"); at != std::string_view::npos; at = s.find("<!ENTITY", at + 1)) {
        const std::size_t open = s.find_first_of("\"'", at);
        const std::size_t close = open == std::string_view::npos ? open : s.find(s[open], open + 1);
        if (close == std::string_view::npos) {
            return false;
        }
        const std::string_view declared = s.substr(at + 8, open - at - 8);
        if (declared.find("SYSTEM") != std::string_view::npos || declared.find("PUBLIC") != std::string_view::npos ||
            declared.find('%') != std::string_view::npos ||
            s.substr(open + 1, close - open - 1).find_first_of("<>&%") != std::string_view::npos) {
            return false;
        }
    }
    return true;
}

/// Whether a link's value stays: a place in the drawing itself, or a picture carried along that is no drawing.
bool stays(std::string_view value) {
    const std::size_t from = value.find_first_not_of(kSpace);
    if (from == std::string_view::npos || value[from] == '#') {
        return true;
    }
    value.remove_prefix(from);
    const std::size_t comma = value.find(',');
    if (!value.starts_with("data:") || comma == std::string_view::npos ||
        !value.substr(0, comma).ends_with(";base64")) {
        return false;
    }
    value.remove_prefix(comma + 1);
    value.remove_prefix(std::min(value.find_first_not_of(kSpace), value.size()));
    // by what it is, not by what it says: PNG, JPEG, GIF, WebP
    return value.starts_with("iVBORw0KGgo") || value.starts_with("/9j/") || value.starts_with("R0lGOD") ||
           value.starts_with("UklGR");
}

/// Calls `use` with the id of every url(#id) in `text`.
template <typename F>
void each_url(std::string_view text, F use) {
    for (std::size_t at = text.find("url("); at != std::string_view::npos; at = text.find("url(", at + 4)) {
        const std::size_t hash = text.find_first_not_of(" \t\r\n\"'", at + 4);
        if (hash == std::string_view::npos || text[hash] != '#') {
            continue;
        }
        const std::size_t end = text.find_first_of(" \t\r\n\"')", hash);
        use(text.substr(hash + 1, std::min(end, text.size()) - hash - 1));
    }
}

/// Where markup that ends with `end` stops, from `at`; npos when it never does.
std::size_t past(std::string_view s, std::size_t at, std::string_view end) {
    const std::size_t e = s.find(end, at);
    return e == std::string_view::npos ? e : e + end.size();
}

/// Past the DOCTYPE at `at`; npos when it is cut short or gives elements attributes (a link among them, perhaps).
std::size_t past_doctype(std::string_view s, std::size_t at) {
    bool inside = false;  // its own declarations, in [ ]
    for (std::size_t i = at + 2; i < s.size();) {
        const std::string_view rest = s.substr(i);
        if (rest.starts_with("<!--")) {
            i = past(s, i + 4, "-->");
        } else if (rest.starts_with("<?")) {
            i = past(s, i + 2, "?>");
        } else if (rest.starts_with("<!ATTLIST")) {
            return std::string_view::npos;
        } else if (s[i] == '"' || s[i] == '\'') {
            i = past(s, i + 1, s.substr(i, 1));
        } else if (s[i] == '[' || s[i] == ']') {
            if (inside == (s[i] == '[')) {
                return std::string_view::npos;
            }
            inside = !inside;
            ++i;
        } else if (s[i] == '>' && !inside) {
            return i + 1;
        } else {
            ++i;
        }
    }
    return std::string_view::npos;
}

/// Past the tag at `at`; npos when it isn't written as XML wants it: readers may then differ about what is in it.
std::size_t past_tag(std::string_view s, std::size_t at) {
    const auto space = [&](std::size_t i) { return std::min(s.find_first_not_of(kSpace, i), s.size()); };
    const auto name = [&](std::size_t i) { return std::min(s.find_first_of(" \t\r\n\"'=<>/&", i), s.size()); };
    const bool closing = s.substr(at).starts_with("</");
    const std::size_t from = at + (closing ? 2 : 1);
    std::size_t i = name(from);
    if (i == from) {
        return std::string_view::npos;
    }
    while (true) {
        const std::size_t next = space(i);
        if (s.substr(next).starts_with(">")) {
            return next + 1;
        }
        if (!closing && s.substr(next).starts_with("/>")) {
            return next + 2;
        }
        const std::size_t end = name(next);
        const std::size_t eq = space(end);
        if (closing || next == i || end == next || eq == s.size() || s[eq] != '=') {
            return std::string_view::npos;
        }
        const std::size_t quote = space(eq + 1);
        if (quote == s.size() || (s[quote] != '"' && s[quote] != '\'')) {
            return std::string_view::npos;
        }
        const std::size_t close = s.find(s[quote], quote + 1);
        if (close == std::string_view::npos || s.substr(quote, close - quote).find('<') != std::string_view::npos) {
            return std::string_view::npos;
        }
        i = close + 1;
    }
}

/// Whether the text is in an encoding in which ASCII characters are themselves.
bool plain_encoding(std::string_view declaration) {
    const std::size_t at = declaration.find("encoding");
    if (at == std::string_view::npos) {
        return true;
    }
    const std::size_t from = declaration.find_first_of("\"'", at);
    if (from == std::string_view::npos) {
        return false;
    }
    const std::string name = office_xml::lower(std::string(declaration.substr(from + 1)));
    return name.starts_with("utf-8") || name.starts_with("us-ascii") || name.starts_with("iso-8859-") ||
           name.starts_with("windows-125");
}

/// Takes out what is no element or text, in place: comments, the DOCTYPE and instructions (a style sheet's names a file
/// that Qt opens). `out` keeps the first two and the XML declaration. False: not written as XML wants it.
bool only_elements(std::string& s, std::string& out) {
    constexpr std::string_view kBom = "\xEF\xBB\xBF";
    const std::size_t start = std::string_view(s).starts_with(kBom) ? kBom.size() : 0;
    for (std::size_t at = s.find('<'); at != std::string::npos; at = s.find('<', at)) {
        const std::string_view rest = std::string_view(s).substr(at);
        std::size_t end = 0;
        bool blank = true;
        if (rest.starts_with("<!--")) {
            end = past(s, at + 4, "-->");
        } else if (rest.starts_with("<![CDATA[")) {
            end = past(s, at + 9, "]]>");
            blank = false;
        } else if (rest.starts_with("<?")) {
            end = past(s, at + 2, "?>");
            if (end != std::string::npos) {
                if (at == start && rest.starts_with("<?xml") && kSpace.find(rest[5]) != std::string_view::npos) {
                    if (!plain_encoding(rest.substr(0, end - at))) {
                        return false;
                    }
                } else {
                    std::fill(out.begin() + static_cast<std::ptrdiff_t>(at), out.begin() + static_cast<std::ptrdiff_t>(end), ' ');
                }
            }
        } else if (rest.starts_with("<!DOCTYPE")) {
            end = past_doctype(s, at);
        } else {
            end = past_tag(s, at);
            blank = false;
        }
        if (end == std::string::npos) {
            return false;
        }
        if (blank) {
            std::fill(s.begin() + static_cast<std::ptrdiff_t>(at), s.begin() + static_cast<std::ptrdiff_t>(end), ' ');
        }
        at = end;
    }
    return true;
}

struct Node {
    std::vector<std::size_t> children;    // elements in it
    std::vector<std::string> uses;        // ids it draws
    std::size_t drawn = 1;                // with all of those
    std::size_t depth = 1;
    int state = 0;  // 0: not counted yet, 1: being counted, 2: done
};

}  // namespace

std::optional<std::string> prepare(std::string_view svg, std::size_t max_drawn) {
    // (a NUL: UTF-16, which the checks below can't read)
    if (svg.size() > MAX_BYTES || svg.find('\0') != std::string_view::npos || !plain_entities(svg)) {
        return std::nullopt;
    }
    std::string out(svg);
    std::string elements(svg);  // the same length, so places in it are places in `out`
    if (!only_elements(elements, out)) {
        return std::nullopt;
    }
    std::vector<Node> nodes(1);  // the first stands for the file
    std::vector<std::size_t> open{0};
    std::unordered_map<std::string, std::vector<std::size_t>> ids;
    std::vector<std::string> style_uses;
    bool drawing = false;
    bool style = false;
    Reader reader(elements);
    for (Token t = reader.next(); t.type != Token::Type::End; t = reader.next()) {
        if (t.type == Token::Type::Text) {
            if (style) {
                each_url(t.text, [&](std::string_view id) { style_uses.emplace_back(id); });
            }
            continue;
        }
        if (t.type == Token::Type::Close) {
            style = false;
            if (open.size() > 1) {
                open.pop_back();
            }
            continue;
        }
        if (nodes.size() > max_drawn || open.size() > MAX_DEPTH) {
            return std::nullopt;
        }
        drawing = drawing || t.name == "svg";
        style = t.name == "style" && !t.empty;
        const std::size_t me = nodes.size();
        nodes.emplace_back();
        nodes[open.back()].children.push_back(me);
        // the attributes, with their places in the file
        for (std::size_t i = 0; i < t.attrs.size();) {
            const std::size_t eq = t.attrs.find('=', i);
            const std::size_t quote = eq == std::string_view::npos ? eq : t.attrs.find_first_of("\"'", eq);
            const std::size_t close = quote == std::string_view::npos ? quote : t.attrs.find(t.attrs[quote], quote + 1);
            if (close == std::string_view::npos) {
                break;
            }
            std::string_view key = t.attrs.substr(i, eq - i);
            key.remove_prefix(std::min(key.find_first_not_of(kSpace), key.size()));
            key = office_xml::local(key.substr(0, std::min(key.find_first_of(kSpace), key.size())));
            const std::string_view raw = t.attrs.substr(quote + 1, close - quote - 1);
            i = close + 1;
            if (key == "href") {
                if (!stays(raw)) {
                    const auto at = static_cast<std::size_t>(raw.data() - elements.data());
                    std::fill_n(out.begin() + static_cast<std::ptrdiff_t>(at), raw.size(), ' ');
                } else if (const auto hash = raw.find_first_not_of(kSpace); hash != std::string_view::npos && raw[hash] == '#') {
                    nodes[me].uses.push_back(office_xml::decode(raw.substr(hash + 1)));
                }
            } else if (key == "id") {
                ids[office_xml::decode(raw)].push_back(me);
            } else if (raw.find("url") != std::string_view::npos || raw.find('&') != std::string_view::npos) {
                each_url(office_xml::decode(raw), [&](std::string_view id) { nodes[me].uses.emplace_back(id); });
            }
        }
        if (!t.empty) {
            open.push_back(me);
        }
    }
    if (!drawing) {
        return std::nullopt;
    }
    // how much it draws: every element with what is in it and what it uses, each counted once and added where it is used
    const auto parts = [&](std::size_t n) {
        std::vector<std::size_t> all = nodes[n].children;
        for (const std::string& id : nodes[n].uses) {
            if (const auto it = ids.find(id); it != ids.end()) {
                all.insert(all.end(), it->second.begin(), it->second.end());
            }
        }
        return all;
    };
    struct Step {
        std::size_t node;
        std::vector<std::size_t> parts;
        std::size_t next = 0;
    };
    std::vector<Step> stack;
    stack.push_back({0, parts(0)});
    nodes[0].state = 1;
    while (!stack.empty()) {
        Step& s = stack.back();
        if (s.next < s.parts.size()) {
            const std::size_t part = s.parts[s.next];
            if (nodes[part].state == 1) {
                return std::nullopt;  // it uses itself
            }
            if (nodes[part].state == 0) {
                nodes[part].state = 1;
                stack.push_back({part, parts(part)});  // (`s` is gone)
                continue;
            }
            Node& whole = nodes[s.node];
            whole.drawn = std::min(whole.drawn + nodes[part].drawn, max_drawn + 1);
            whole.depth = std::max(whole.depth, nodes[part].depth + 1);
            ++s.next;
            continue;
        }
        if (nodes[s.node].drawn > max_drawn || nodes[s.node].depth > MAX_DEPTH) {
            return std::nullopt;
        }
        nodes[s.node].state = 2;
        stack.pop_back();
    }
    // what the style sheet draws with may be used by every element
    std::size_t styled = 0;
    for (const std::string& id : style_uses) {
        if (const auto it = ids.find(id); it != ids.end()) {
            for (const std::size_t n : it->second) {
                styled = std::max(styled, nodes[n].drawn);
            }
        }
    }
    if (styled > 0 && nodes[0].drawn > max_drawn / styled) {
        return std::nullopt;
    }
    return out;
}

}  // namespace fileem::svg_safe
