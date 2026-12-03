#include "core/docx.h"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <charconv>
#include <map>
#include <string_view>

namespace fileem::docx {

namespace {

// ---- a small XML pull reader: elements, attributes, text; enough for Office's parts ----

struct Token {
    enum class Type { Open, Close, Text, End } type = Type::End;
    std::string_view name;   // the local name (after any "w:" prefix)
    std::string_view attrs;  // the raw attributes of an opening tag
    bool empty = false;      // <x/>: no Close follows
    std::string_view text;   // raw text (entities not yet decoded)
};

std::string_view local(std::string_view qname) {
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

void append_utf8(std::string& out, std::uint32_t cp) {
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
std::string decode(std::string_view raw) {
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
std::optional<std::string> attr(std::string_view attrs, std::string_view name) {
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
bool toggle_on(std::string_view attrs) {
    const auto v = attr(attrs, "val");
    return !v || !(*v == "0" || *v == "false" || *v == "off" || *v == "none");
}

std::string lower(std::string s) {
    for (char& c : s) {
        if (c >= 'A' && c <= 'Z') {
            c = static_cast<char>(c - 'A' + 'a');
        }
    }
    return s;
}

std::string as_string(const std::optional<std::vector<std::uint8_t>>& bytes) {
    return bytes ? std::string(bytes->begin(), bytes->end()) : std::string();
}

// ---- styles.xml: which paragraph styles are headings ----

/// Style id -> heading level (1..6; 0 for the title).
std::map<std::string, int> heading_styles(const std::string& xml) {
    std::map<std::string, int> out;
    Reader r(xml);
    std::string id;
    for (Token t = r.next(); t.type != Token::Type::End; t = r.next()) {
        if (t.type == Token::Type::Open && t.name == "style") {
            id = attr(t.attrs, "styleId").value_or("");
        } else if (t.type == Token::Type::Open && !id.empty() && t.name == "name") {
            const std::string n = lower(attr(t.attrs, "val").value_or(""));
            if (n == "title") {
                out[id] = 0;
            } else if (n.size() == 9 && n.starts_with("heading ") && n[8] >= '1' && n[8] <= '9') {
                out[id] = std::min(6, n[8] - '0');
            }
        } else if (t.type == Token::Type::Open && !id.empty() && t.name == "outlineLvl" && !out.contains(id)) {
            const std::string v = attr(t.attrs, "val").value_or("9");
            if (v.size() == 1 && v[0] >= '0' && v[0] <= '5') {
                out[id] = v[0] - '0' + 1;
            }
        } else if (t.type == Token::Type::Close && t.name == "style") {
            id.clear();
        }
    }
    return out;
}

// ---- numbering.xml: which lists are numbered ----

/// (numId, level) -> numbered (true) or bullets (false).
std::map<std::pair<std::string, int>, bool> list_kinds(const std::string& xml) {
    std::map<std::string, std::map<int, bool>> abstract;  // abstractNumId -> level -> numbered
    std::map<std::string, std::string> nums;             // numId -> abstractNumId
    Reader r(xml);
    std::string abstract_id, num_id;
    int level = -1;
    for (Token t = r.next(); t.type != Token::Type::End; t = r.next()) {
        if (t.type == Token::Type::Open) {
            if (t.name == "abstractNum") {
                abstract_id = attr(t.attrs, "abstractNumId").value_or("");
            } else if (t.name == "lvl" && !abstract_id.empty()) {
                level = std::atoi(attr(t.attrs, "ilvl").value_or("0").c_str());
            } else if (t.name == "numFmt" && !abstract_id.empty() && level >= 0) {
                const std::string fmt = attr(t.attrs, "val").value_or("bullet");
                abstract[abstract_id][level] = fmt != "bullet" && fmt != "none";
            } else if (t.name == "num" && !t.empty) {
                num_id = attr(t.attrs, "numId").value_or("");
            } else if (t.name == "abstractNumId" && !num_id.empty()) {
                nums[num_id] = attr(t.attrs, "val").value_or("");
            }
        } else if (t.type == Token::Type::Close) {
            if (t.name == "abstractNum") {
                abstract_id.clear();
                level = -1;
            } else if (t.name == "lvl") {
                level = -1;
            } else if (t.name == "num") {
                num_id.clear();
            }
        }
    }
    std::map<std::pair<std::string, int>, bool> out;
    for (const auto& [num, abs] : nums) {
        if (const auto it = abstract.find(abs); it != abstract.end()) {
            for (const auto& [lvl, numbered] : it->second) {
                out[{num, lvl}] = numbered;
            }
        }
    }
    return out;
}

// ---- document.xml ----

void escape_html(std::string& out, std::string_view text) {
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

class Converter {
public:
    Converter(std::map<std::string, int> headings, std::map<std::pair<std::string, int>, bool> lists)
        : headings_(std::move(headings)), lists_(std::move(lists)) {}

    Document run(const std::string& xml) {
        html_ = "<html><head><meta charset=\"utf-8\"><style>"
                "table{border-collapse:collapse;margin:6px 0} td{border:1px solid gray;padding:3px 6px}"
                "</style></head><body>";
        Reader r(xml);
        for (Token t = r.next(); t.type != Token::Type::End && !full(); t = r.next()) {
            if (skip_ > 0) {
                if (t.type == Token::Type::Open && !t.empty && t.name == skip_name_) {
                    ++skip_;
                } else if (t.type == Token::Type::Close && t.name == skip_name_) {
                    --skip_;
                }
                continue;
            }
            if (t.type == Token::Type::Open) {
                open(t);
            } else if (t.type == Token::Type::Close) {
                close(t.name);
            } else if (t.type == Token::Type::Text && in_text_) {
                add_text(decode(t.text));
            }
        }
        if (in_paragraph_) {
            end_paragraph();
        }
        close_lists(0);
        while (table_depth_ > 0) {
            html_ += "</td></tr></table>";
            --table_depth_;
        }
        html_ += "</body></html>";
        Document d;
        d.truncated = full();
        while (!text_.empty() && text_.back() == '\n') {
            text_.pop_back();
        }
        d.text = std::move(text_);
        d.text += '\n';
        d.html = std::move(html_);
        return d;
    }

private:
    bool full() const { return text_.size() >= MAX_TEXT_BYTES; }

    void skip(std::string_view name, bool empty) {
        if (!empty) {
            skip_ = 1;
            skip_name_ = std::string(name);
        }
    }

    void open(const Token& t) {
        const std::string_view n = t.name;
        if (n == "p") {
            if (in_paragraph_) {
                end_paragraph();  // a paragraph inside one (a text box): end the outer first
            }
            in_paragraph_ = !t.empty;
            style_.clear();
            num_id_.clear();
            level_ = 0;
            para_html_.clear();
            para_text_.clear();
            if (t.empty) {
                end_paragraph_empty();
            }
        } else if (n == "pStyle") {
            style_ = attr(t.attrs, "val").value_or("");
        } else if (n == "numId") {
            num_id_ = attr(t.attrs, "val").value_or("");
        } else if (n == "ilvl") {
            level_ = std::clamp(std::atoi(attr(t.attrs, "val").value_or("0").c_str()), 0, 8);
        } else if (n == "r") {
            bold_ = italic_ = underline_ = strike_ = false;
        } else if (n == "pPr") {
            in_para_props_ = !t.empty;
        } else if (n == "rPr") {
            in_run_props_ = !t.empty;
        } else if (in_run_props_ && n == "b") {
            bold_ = toggle_on(t.attrs);
        } else if (in_run_props_ && n == "i") {
            italic_ = toggle_on(t.attrs);
        } else if (in_run_props_ && n == "u") {
            underline_ = toggle_on(t.attrs);
        } else if (in_run_props_ && (n == "strike" || n == "dstrike")) {
            strike_ = toggle_on(t.attrs);
        } else if (n == "t") {
            in_text_ = !t.empty;
        } else if (n == "tab" && in_paragraph_ && !in_para_props_) {  // in pPr: a tab stop's definition
            add_text("\t");
        } else if ((n == "br" || n == "cr") && in_paragraph_) {
            para_html_ += "<br>";
            para_text_ += '\n';
        } else if (n == "noBreakHyphen") {
            add_text("-");
        } else if (n == "del" || n == "delText" || n == "instrText" || n == "Fallback" || n == "pPrChange" ||
                   n == "rPrChange" || n == "footnoteReference" || n == "commentReference") {
            skip(n, t.empty);
        } else if (n == "drawing" || n == "pict" || n == "object") {
            add_marker("[picture]");
            skip(n, t.empty);
        } else if (n == "tbl") {
            if (in_paragraph_) {
                end_paragraph();
            }
            close_lists(0);
            html_ += "<table>";
            ++table_depth_;
        } else if (n == "tr" && table_depth_ > 0) {
            html_ += "<tr>";
            first_cell_ = true;
        } else if (n == "tc" && table_depth_ > 0) {
            html_ += "<td>";
            if (!first_cell_) {
                text_ += '\t';
            }
            first_cell_ = false;
            cell_start_ = true;
        }
    }

    void close(std::string_view n) {
        if (n == "p") {
            if (in_paragraph_) {
                end_paragraph();
            }
        } else if (n == "pPr") {
            in_para_props_ = false;
        } else if (n == "rPr") {
            in_run_props_ = false;
        } else if (n == "t") {
            in_text_ = false;
        } else if (n == "tc" && table_depth_ > 0) {
            if (in_paragraph_) {
                end_paragraph();
            }
            close_lists(0);
            html_ += "</td>";
        } else if (n == "tr" && table_depth_ > 0) {
            html_ += "</tr>";
            text_ += '\n';
        } else if (n == "tbl" && table_depth_ > 0) {
            html_ += "</table>";
            --table_depth_;
            if (!text_.empty() && text_.back() != '\n') {
                text_ += '\n';
            }
        }
    }

    void add_text(const std::string& s) {
        if (!in_paragraph_) {
            return;
        }
        std::string open_tags, close_tags;
        if (bold_) {
            open_tags += "<b>";
            close_tags.insert(0, "</b>");
        }
        if (italic_) {
            open_tags += "<i>";
            close_tags.insert(0, "</i>");
        }
        if (underline_) {
            open_tags += "<u>";
            close_tags.insert(0, "</u>");
        }
        if (strike_) {
            open_tags += "<s>";
            close_tags.insert(0, "</s>");
        }
        para_html_ += open_tags;
        escape_html(para_html_, s);
        para_html_ += close_tags;
        para_text_ += s;
    }

    void add_marker(std::string_view marker) {
        if (in_paragraph_) {
            para_html_ += "<i>";
            escape_html(para_html_, marker);
            para_html_ += "</i>";
            para_text_ += marker;
        }
    }

    void end_paragraph_empty() {
        para_html_.clear();
        para_text_.clear();
        in_paragraph_ = true;
        end_paragraph();
    }

    void close_lists(std::size_t keep) {
        while (list_stack_.size() > keep) {
            html_ += list_stack_.back() ? "</ol>" : "</ul>";
            list_stack_.pop_back();
        }
    }

    void end_paragraph() {
        in_paragraph_ = false;
        const auto heading = headings_.find(style_);
        const bool in_list = !num_id_.empty() && num_id_ != "0";
        // plain text: a cell's paragraphs stay on one line, split by spaces
        const bool in_cell = table_depth_ > 0;
        if (in_list) {
            const auto kind = lists_.find({num_id_, level_});
            const bool numbered = kind != lists_.end() && kind->second;
            // HTML: one list per level, opened and closed as the levels change
            if (list_stack_.size() > static_cast<std::size_t>(level_) + 1) {
                close_lists(static_cast<std::size_t>(level_) + 1);
            }
            if (list_stack_.size() == static_cast<std::size_t>(level_) + 1 && list_stack_.back() != numbered) {
                close_lists(static_cast<std::size_t>(level_));
            }
            while (list_stack_.size() < static_cast<std::size_t>(level_) + 1) {
                html_ += numbered ? "<ol>" : "<ul>";
                list_stack_.push_back(numbered);
            }
            html_ += "<li>" + para_html_ + "</li>";
            // plain text: counters per list and level, deeper levels start again
            std::string mark = "• ";
            if (numbered) {
                auto& counters = counters_[num_id_];
                counters.resize(9, 0);
                ++counters[static_cast<std::size_t>(level_)];
                for (std::size_t l = static_cast<std::size_t>(level_) + 1; l < counters.size(); ++l) {
                    counters[l] = 0;
                }
                mark = std::to_string(counters[static_cast<std::size_t>(level_)]) + ". ";
            }
            put_text(std::string(static_cast<std::size_t>(level_) * 2, ' ') + mark + para_text_, in_cell);
            return;
        }
        close_lists(0);
        if (heading != headings_.end()) {
            const int h = std::max(1, heading->second);
            html_ += "<h" + std::to_string(h) + ">" + para_html_ + "</h" + std::to_string(h) + ">";
        } else {
            html_ += "<p>" + (para_html_.empty() ? std::string("&nbsp;") : para_html_) + "</p>";
        }
        put_text(para_text_, in_cell);
    }

    void put_text(const std::string& line, bool in_cell) {
        if (in_cell) {
            if (!cell_start_ && !line.empty()) {
                text_ += ' ';
            }
            for (const char c : line) {
                text_ += c == '\n' || c == '\t' ? ' ' : c;
            }
            cell_start_ = cell_start_ && line.empty();
        } else {
            text_ += line;
            text_ += '\n';
        }
    }

    std::map<std::string, int> headings_;
    std::map<std::pair<std::string, int>, bool> lists_;
    std::map<std::string, std::vector<int>> counters_;
    std::string html_, text_;
    std::string para_html_, para_text_;
    std::string style_, num_id_;
    int level_ = 0;
    bool in_paragraph_ = false, in_para_props_ = false, in_run_props_ = false, in_text_ = false;
    bool bold_ = false, italic_ = false, underline_ = false, strike_ = false;
    int skip_ = 0;
    std::string skip_name_;
    int table_depth_ = 0;
    bool first_cell_ = true, cell_start_ = true;
    std::vector<bool> list_stack_;  // open HTML lists: numbered or not
};

}  // namespace

std::optional<Document> read(const ReadPart& read_part) {
    const auto document = read_part("word/document.xml");
    if (!document) {
        return std::nullopt;
    }
    Converter c(heading_styles(as_string(read_part("word/styles.xml"))),
                list_kinds(as_string(read_part("word/numbering.xml"))));
    return c.run(std::string(document->begin(), document->end()));
}

bool is_docx(std::string_view extension) {
    return extension == "docx" || extension == "docm" || extension == "dotx" || extension == "dotm";
}

}  // namespace fileem::docx
