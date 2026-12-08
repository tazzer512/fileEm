#include "core/office_docs.h"

#include "core/office_xml.h"

#include <map>
#include <vector>

namespace fileem::office_docs {

namespace {

using namespace office_xml;

constexpr const char* kHead =
    "<html><head><meta charset=\"utf-8\"><style>"
    "table{border-collapse:collapse;margin:6px 0} td,th{border:1px solid gray;padding:3px 6px}"
    "th{font-weight:normal;color:gray}"
    "</style></head><body>";

/// A relationship id attribute ("r:id", any prefix): Office elements also carry an unprefixed "id" (sldId's number),
/// so the local name alone isn't enough.
std::optional<std::string> rel_id(std::string_view attrs) {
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
        if (key.find(':') != std::string_view::npos && local(key) == "id") {
            return decode(attrs.substr(q + 1, close - q - 1));
        }
        i = close + 1;
    }
    return std::nullopt;
}

/// Relationship id -> resolved part name, from a .rels part.
std::map<std::string, std::string> relationships(const std::string& xml, std::string_view folder) {
    std::map<std::string, std::string> out;
    Reader r(xml);
    for (Token t = r.next(); t.type != Token::Type::End; t = r.next()) {
        if (t.type == Token::Type::Open && t.name == "Relationship") {
            if (attr(t.attrs, "TargetMode").value_or("") == "External") {
                continue;
            }
            const auto id = attr(t.attrs, "Id");
            const auto target = attr(t.attrs, "Target");
            if (id && target) {
                out[*id] = resolve_target(folder, *target);
            }
        }
    }
    return out;
}

/// The parts a main part lists in order (sldId or sheet elements), as (resolved part, the element's attributes).
std::vector<std::pair<std::string, std::string>> listed_parts(const std::string& main_xml, std::string_view element,
                                                              const std::map<std::string, std::string>& rels,
                                                              std::size_t max) {
    std::vector<std::pair<std::string, std::string>> out;
    Reader r(main_xml);
    for (Token t = r.next(); t.type != Token::Type::End && out.size() < max + 1; t = r.next()) {
        if (t.type == Token::Type::Open && t.name == element) {
            if (const auto id = rel_id(t.attrs)) {
                if (const auto it = rels.find(*id); it != rels.end() && !it->second.empty()) {
                    out.emplace_back(it->second, std::string(t.attrs));
                }
            }
        }
    }
    return out;
}

std::string column_name(std::size_t col) {
    std::string s;
    ++col;
    while (col > 0) {
        s.insert(s.begin(), static_cast<char>('A' + (col - 1) % 26));
        col = (col - 1) / 26;
    }
    return s;
}

/// HTML and text output with the shared size limit.
struct Out {
    std::string html = kHead;
    std::string text;
    bool truncated = false;

    bool full() {
        if (text.size() >= docx::MAX_TEXT_BYTES) {
            truncated = true;
        }
        return truncated;
    }

    docx::Document done() {
        html += "</body></html>";
        return {std::move(html), std::move(text), truncated};
    }
};

// ---- PowerPoint ----

void add_slide(Out& out, std::size_t number, const std::string& xml) {
    out.html += "<h2>Slide " + std::to_string(number) + "</h2>";
    if (!out.text.empty()) {
        out.text += '\n';
    }
    out.text += "Slide " + std::to_string(number) + "\n";
    Reader r(xml);
    bool title = false;         // in a title placeholder's shape
    int table_depth = 0;
    bool first_cell = true;
    std::string cell_html, cell_text;
    bool in_cell = false;
    bool in_t = false;
    bool in_para = false;
    std::string para_html, para_text;
    for (Token t = r.next(); t.type != Token::Type::End && !out.full(); t = r.next()) {
        if (t.type == Token::Type::Open) {
            if (t.name == "sp") {
                title = false;
            } else if (t.name == "ph") {
                const std::string type = attr(t.attrs, "type").value_or("");
                title = type == "title" || type == "ctrTitle";
            } else if (t.name == "tbl" && !t.empty) {
                ++table_depth;
                out.html += "<table>";
            } else if (t.name == "tr" && table_depth > 0 && !t.empty) {
                out.html += "<tr>";
                first_cell = true;
            } else if (t.name == "tc" && table_depth > 0) {
                in_cell = !t.empty;
                cell_html.clear();
                cell_text.clear();
                if (t.empty) {
                    out.html += "<td></td>";
                    out.text += first_cell ? "" : "\t";
                    first_cell = false;
                }
            } else if (t.name == "p" && !t.empty) {
                in_para = true;
                para_html.clear();
                para_text.clear();
            } else if (t.name == "t" && !t.empty && in_para) {
                in_t = true;
            } else if (t.name == "br" && in_para) {
                para_html += "<br>";
                para_text += ' ';
            }
        } else if (t.type == Token::Type::Text) {
            if (in_t) {
                const std::string s = decode(t.text);
                escape_html(para_html, s);
                para_text += s;
            }
        } else if (t.type == Token::Type::Close) {
            if (t.name == "t") {
                in_t = false;
            } else if (t.name == "p" && in_para) {
                in_para = false;
                if (in_cell) {
                    if (!cell_text.empty()) {
                        cell_html += "<br>";
                        cell_text += ' ';
                    }
                    cell_html += para_html;
                    cell_text += para_text;
                } else if (!para_text.empty()) {
                    out.html += title ? "<h3>" + para_html + "</h3>" : "<p>" + para_html + "</p>";
                    out.text += para_text;
                    out.text += '\n';
                }
            } else if (t.name == "tc" && in_cell) {
                in_cell = false;
                out.html += "<td>" + cell_html + "</td>";
                if (!first_cell) {
                    out.text += '\t';
                }
                out.text += cell_text;
                first_cell = false;
            } else if (t.name == "tr" && table_depth > 0) {
                out.html += "</tr>";
                out.text += '\n';
            } else if (t.name == "tbl" && table_depth > 0) {
                --table_depth;
                out.html += "</table>";
            } else if (t.name == "sp") {
                title = false;
            }
        }
    }
    while (table_depth-- > 0) {
        out.html += "</table>";
    }
}

// ---- Excel ----

std::vector<std::string> shared_strings(const std::string& xml) {
    std::vector<std::string> out;
    Reader r(xml);
    bool in_si = false, in_t = false;
    int skip = 0;  // inside <rPh> (phonetic hints): not part of the text
    std::string cur;
    for (Token t = r.next(); t.type != Token::Type::End; t = r.next()) {
        if (t.type == Token::Type::Open) {
            if (t.name == "si") {
                in_si = !t.empty;
                cur.clear();
                if (t.empty) {
                    out.emplace_back();
                }
            } else if (t.name == "rPh" && !t.empty) {
                ++skip;
            } else if (t.name == "t" && !t.empty && in_si && skip == 0) {
                in_t = true;
            }
        } else if (t.type == Token::Type::Text && in_t) {
            cur += decode(t.text);
        } else if (t.type == Token::Type::Close) {
            if (t.name == "t") {
                in_t = false;
            } else if (t.name == "rPh" && skip > 0) {
                --skip;
            } else if (t.name == "si" && in_si) {
                in_si = false;
                out.push_back(std::move(cur));
                cur.clear();
            }
        }
    }
    return out;
}

void add_sheet(Out& out, const std::string& name, const std::string& xml, const std::vector<std::string>& strings) {
    out.html += "<h2>";
    escape_html(out.html, name);
    out.html += "</h2>";
    if (!out.text.empty()) {
        out.text += '\n';
    }
    out.text += name + "\n";

    // the rows first (number, cells by column), then the table: its width is the widest row's
    std::vector<std::pair<std::size_t, std::map<std::size_t, std::string>>> rows;
    std::size_t width = 0;
    Reader r(xml);
    std::map<std::size_t, std::string>* row = nullptr;
    std::size_t next_row = 1, next_col = 0, col = 0;
    std::string type, value;
    bool in_cell = false, in_value = false, in_inline = false, in_t = false;
    for (Token t = r.next(); t.type != Token::Type::End; t = r.next()) {
        if (t.type == Token::Type::Open) {
            if (t.name == "row") {
                if (rows.size() >= MAX_ROWS) {
                    out.truncated = true;
                    break;
                }
                std::size_t number = next_row;
                if (const auto n = attr(t.attrs, "r")) {
                    number = std::strtoull(n->c_str(), nullptr, 10);
                }
                next_row = number + 1;
                next_col = 0;
                rows.emplace_back(number, std::map<std::size_t, std::string>{});
                row = &rows.back().second;
                if (t.empty) {
                    row = nullptr;
                }
            } else if (t.name == "c" && row != nullptr) {
                const auto ref = attr(t.attrs, "r");
                const auto c = ref ? column_of(*ref) : std::nullopt;
                col = c.value_or(next_col);
                next_col = col + 1;
                type = attr(t.attrs, "t").value_or("");
                value.clear();
                in_cell = !t.empty;
            } else if (in_cell && t.name == "v" && !t.empty) {
                in_value = true;
            } else if (in_cell && t.name == "is" && !t.empty) {
                in_inline = true;
            } else if (in_inline && t.name == "t" && !t.empty) {
                in_t = true;
            }
        } else if (t.type == Token::Type::Text) {
            if (in_value || in_t) {
                value += decode(t.text);
            }
        } else if (t.type == Token::Type::Close) {
            if (t.name == "v") {
                in_value = false;
            } else if (t.name == "t") {
                in_t = false;
            } else if (t.name == "is") {
                in_inline = false;
            } else if (t.name == "c" && in_cell && row != nullptr) {
                in_cell = false;
                std::string shown = value;
                if (type == "s") {
                    const std::size_t i = std::strtoull(value.c_str(), nullptr, 10);
                    shown = i < strings.size() ? strings[i] : std::string();
                } else if (type == "b") {
                    shown = value == "1" ? "TRUE" : value == "0" ? "FALSE" : value;
                }
                if (shown.empty()) {
                    continue;
                }
                if (col >= MAX_COLUMNS) {
                    out.truncated = true;
                    continue;
                }
                (*row)[col] = std::move(shown);
                width = std::max(width, col + 1);
            } else if (t.name == "row") {
                row = nullptr;
                in_cell = in_value = in_inline = in_t = false;  // a cell left open ends with its row
            }
        }
    }

    if (width == 0) {
        out.html += "<p><i>(empty)</i></p>";
        out.text += "(empty)\n";
        return;
    }
    out.html += "<table><tr><th></th>";
    for (std::size_t c = 0; c < width; ++c) {
        out.html += "<th>" + column_name(c) + "</th>";
    }
    out.html += "</tr>";
    for (const auto& [number, cells] : rows) {
        if (cells.empty()) {
            continue;
        }
        if (out.full()) {
            break;
        }
        out.html += "<tr><th>" + std::to_string(number) + "</th>";
        std::string line;
        for (std::size_t c = 0; c < width; ++c) {
            const auto it = cells.find(c);
            out.html += "<td>";
            if (it != cells.end()) {
                escape_html(out.html, it->second);
            }
            out.html += "</td>";
            if (c > 0) {
                line += '\t';
            }
            if (it != cells.end()) {
                line += it->second;
            }
        }
        while (!line.empty() && line.back() == '\t') {
            line.pop_back();
        }
        out.html += "</tr>";
        out.text += line;
        out.text += '\n';
    }
    out.html += "</table>";
}

}  // namespace

std::string resolve_target(std::string_view folder, std::string_view target) {
    std::vector<std::string> parts;
    auto push = [&parts](std::string_view path) {
        std::size_t i = 0;
        while (i <= path.size()) {
            const std::size_t slash = std::min(path.find('/', i), path.size());
            const std::string_view piece = path.substr(i, slash - i);
            if (piece == "..") {
                if (parts.empty()) {
                    return false;
                }
                parts.pop_back();
            } else if (!piece.empty() && piece != ".") {
                parts.emplace_back(piece);
            }
            i = slash + 1;
        }
        return true;
    };
    if (target.empty()) {
        return {};
    }
    if (target.front() == '/') {
        target.remove_prefix(1);
    } else if (!push(folder)) {
        return {};
    }
    if (!push(target)) {
        return {};
    }
    std::string out;
    for (const auto& p : parts) {
        if (!out.empty()) {
            out += '/';
        }
        out += p;
    }
    return out;
}

std::optional<std::size_t> column_of(std::string_view cell_ref) {
    std::size_t col = 0, letters = 0;
    for (const char ch : cell_ref) {
        const char c = ch >= 'a' && ch <= 'z' ? static_cast<char>(ch - 'a' + 'A') : ch;
        if (c < 'A' || c > 'Z') {
            break;
        }
        col = col * 26 + static_cast<std::size_t>(c - 'A' + 1);
        if (++letters > 3) {
            return std::nullopt;
        }
    }
    if (letters == 0 || col > 16384) {
        return std::nullopt;
    }
    return col - 1;
}

std::optional<docx::Document> read_pptx(const docx::ReadPart& read_part) {
    const auto main = read_part("ppt/presentation.xml");
    if (!main) {
        return std::nullopt;
    }
    const auto rels = relationships(as_string(read_part("ppt/_rels/presentation.xml.rels")), "ppt");
    auto slides = listed_parts(as_string(main), "sldId", rels, MAX_SLIDES);
    Out out;
    if (slides.size() > MAX_SLIDES) {
        slides.resize(MAX_SLIDES);
        out.truncated = true;
    }
    std::size_t number = 0;
    for (const auto& [part, attrs] : slides) {
        if (out.full()) {
            break;
        }
        ++number;
        add_slide(out, number, as_string(read_part(part)));
    }
    if (number == 0) {
        out.html += "<p><i>(no slides)</i></p>";
        out.text += "(no slides)\n";
    }
    return out.done();
}

std::optional<docx::Document> read_xlsx(const docx::ReadPart& read_part) {
    const auto main = read_part("xl/workbook.xml");
    if (!main) {
        return std::nullopt;
    }
    const auto rels = relationships(as_string(read_part("xl/_rels/workbook.xml.rels")), "xl");
    const std::vector<std::string> strings = shared_strings(as_string(read_part("xl/sharedStrings.xml")));
    auto sheets = listed_parts(as_string(main), "sheet", rels, MAX_SHEETS);
    Out out;
    if (sheets.size() > MAX_SHEETS) {
        sheets.resize(MAX_SHEETS);
        out.truncated = true;
    }
    for (const auto& [part, attrs] : sheets) {
        if (out.full()) {
            break;
        }
        add_sheet(out, attr(attrs, "name").value_or("Sheet"), as_string(read_part(part)), strings);
    }
    if (sheets.empty()) {
        out.html += "<p><i>(no sheets)</i></p>";
        out.text += "(no sheets)\n";
    }
    return out.done();
}

bool is_pptx(std::string_view extension) {
    return extension == "pptx" || extension == "pptm" || extension == "ppsx" || extension == "ppsm" ||
           extension == "potx" || extension == "potm";
}

bool is_xlsx(std::string_view extension) {
    return extension == "xlsx" || extension == "xlsm" || extension == "xltx" || extension == "xltm";
}

}  // namespace fileem::office_docs
