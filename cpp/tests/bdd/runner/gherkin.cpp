#include "gherkin.h"

#include <algorithm>
#include <fstream>
#include <sstream>
#include <stdexcept>

namespace fileem::gherkin {

namespace {

std::string trim(const std::string& s) {
    const auto b = s.find_first_not_of(" \t\r\n");
    if (b == std::string::npos) {
        return {};
    }
    const auto e = s.find_last_not_of(" \t\r\n");
    return s.substr(b, e - b + 1);
}

bool starts_with(const std::string& s, const std::string& prefix) {
    return s.compare(0, prefix.size(), prefix) == 0;
}

/// "Scenario: name" -> "name" when `line` starts with the keyword followed by ':'.
bool keyword(const std::string& line, const std::string& kw, std::string& rest) {
    if (!starts_with(line, kw) || line.size() <= kw.size() || line[kw.size()] != ':') {
        return false;
    }
    rest = trim(line.substr(kw.size() + 1));
    return true;
}

std::vector<std::string> split_cells(const std::string& line) {
    std::vector<std::string> cells;
    std::string cell;
    // Skip the leading '|'; a trailing '|' ends the last cell.
    for (std::size_t i = 1; i < line.size(); ++i) {
        const char c = line[i];
        if (c == '\\' && i + 1 < line.size()) {
            const char n = line[++i];
            cell += n == 'n' ? '\n' : n;
        } else if (c == '|') {
            cells.push_back(trim(cell));
            cell.clear();
        } else {
            cell += c;
        }
    }
    if (!trim(cell).empty()) {
        cells.push_back(trim(cell));
    }
    return cells;
}

std::string substitute(std::string text, const std::vector<std::string>& header, const std::vector<std::string>& row) {
    for (std::size_t i = 0; i < header.size() && i < row.size(); ++i) {
        const std::string key = "<" + header[i] + ">";
        for (std::size_t at = text.find(key); at != std::string::npos; at = text.find(key, at + row[i].size())) {
            text.replace(at, key.size(), row[i]);
        }
    }
    return text;
}

struct Examples {
    std::vector<std::string> tags;
    Table table;
};

struct Template {
    std::string name;
    int line = 0;
    std::vector<std::string> tags;
    std::vector<Step> steps;
    std::vector<Examples> examples;
    bool outline = false;
};

}  // namespace

bool Scenario::has_tag(const std::string& tag) const {
    return std::find(tags.begin(), tags.end(), tag) != tags.end();
}

int Scenario::milestone() const {
    int highest = -1;
    for (const auto& t : tags) {
        if (t.size() > 2 && t[0] == '@' && t[1] == 'M' &&
            std::all_of(t.begin() + 2, t.end(), [](unsigned char c) { return c >= '0' && c <= '9'; })) {
            highest = std::max(highest, std::stoi(t.substr(2)));
        }
    }
    return highest;
}

Feature parse_feature(const std::filesystem::path& file) {
    std::ifstream in(file, std::ios::binary);
    if (!in) {
        throw std::runtime_error(file.string() + ": cannot open");
    }
    const auto fail = [&](int line, const std::string& message) -> std::runtime_error {
        return std::runtime_error(file.string() + ":" + std::to_string(line) + ": " + message);
    };

    Feature feature;
    feature.file = file.string();
    std::vector<std::string> feature_tags;
    std::vector<Step> background;
    std::vector<Template> templates;

    enum class In { None, Description, Background, Scenario, Examples } where = In::None;
    std::vector<std::string> pending_tags;
    Step* last_step = nullptr;
    bool in_doc = false;
    std::string doc;
    std::size_t doc_indent = 0;
    std::size_t doc_lines = 0;

    const auto current_steps = [&]() -> std::vector<Step>& {
        return where == In::Background ? background : templates.back().steps;
    };

    std::string raw;
    int line_no = 0;
    while (std::getline(in, raw)) {
        ++line_no;
        const std::string line = trim(raw);
        if (in_doc) {
            if (line == "\"\"\"") {
                in_doc = false;
                last_step->doc_string = doc;
                last_step->has_doc_string = true;
            } else {
                // a blank line is an empty line of the text (it has no indent to take off); lines are counted, so an
                // empty first line isn't lost either
                const std::size_t first = raw.find_first_not_of(" \t");
                const std::string text = first == std::string::npos ? std::string() : raw.substr(std::min(first, doc_indent));
                doc += (doc_lines++ > 0 ? "\n" : "") + text;
            }
            continue;
        }
        if (line.empty() || line[0] == '#') {
            continue;
        }
        std::string rest;
        if (line[0] == '@') {
            std::istringstream words(line);
            for (std::string w; words >> w;) {
                if (w[0] == '#') {
                    break;
                }
                pending_tags.push_back(w);
            }
            continue;
        }
        if (keyword(line, "Feature", rest)) {
            feature.name = rest;
            feature_tags = pending_tags;
            pending_tags.clear();
            where = In::Description;
            continue;
        }
        if (keyword(line, "Background", rest)) {
            where = In::Background;
            last_step = nullptr;
            continue;
        }
        const bool outline = keyword(line, "Scenario Outline", rest) || keyword(line, "Scenario Template", rest);
        if (outline || keyword(line, "Scenario", rest) || keyword(line, "Example", rest)) {
            Template t;
            t.name = rest;
            t.line = line_no;
            t.tags = pending_tags;
            t.outline = outline;
            pending_tags.clear();
            templates.push_back(std::move(t));
            where = In::Scenario;
            last_step = nullptr;
            continue;
        }
        if (keyword(line, "Examples", rest) || keyword(line, "Scenarios", rest)) {
            if (where != In::Scenario && where != In::Examples) {
                throw fail(line_no, "Examples outside a scenario outline");
            }
            if (!templates.back().outline) {
                throw fail(line_no, "Examples in a scenario that is not an outline");
            }
            templates.back().examples.push_back({pending_tags, {}});
            pending_tags.clear();
            where = In::Examples;
            continue;
        }
        if (line == "\"\"\"") {
            if (last_step == nullptr) {
                throw fail(line_no, "doc string without a step");
            }
            in_doc = true;
            doc.clear();
            doc_lines = 0;
            doc_indent = raw.find_first_not_of(" \t");
            continue;
        }
        if (line[0] == '|') {
            if (where == In::Examples) {
                templates.back().examples.back().table.push_back(split_cells(line));
            } else if (last_step != nullptr) {
                last_step->table.push_back(split_cells(line));
            } else {
                throw fail(line_no, "table without a step");
            }
            continue;
        }
        if (where == In::Background || where == In::Scenario) {
            static const char* const keywords[] = {"Given", "When", "Then", "And", "But", "*"};
            bool matched = false;
            for (const char* kw : keywords) {
                const std::string k = kw;
                if (starts_with(line, k + " ")) {
                    Step s;
                    s.keyword = k;
                    s.text = trim(line.substr(k.size()));
                    s.line = line_no;
                    auto& steps = current_steps();
                    steps.push_back(std::move(s));
                    last_step = &steps.back();
                    matched = true;
                    break;
                }
            }
            if (matched) {
                continue;
            }
        }
        // Anything else is free-form description text.
    }
    if (in_doc) {
        throw fail(line_no, "unterminated doc string");
    }
    if (feature.name.empty()) {
        throw fail(1, "no Feature: line");
    }

    for (const auto& t : templates) {
        if (t.steps.empty()) {
            throw fail(t.line, "scenario without steps: " + t.name);
        }
        const auto make = [&](const std::string& name, std::vector<std::string> extra_tags) {
            Scenario s;
            s.feature = feature.name;
            s.name = name;
            s.file = feature.file;
            s.line = t.line;
            s.tags = feature_tags;
            s.tags.insert(s.tags.end(), t.tags.begin(), t.tags.end());
            s.tags.insert(s.tags.end(), extra_tags.begin(), extra_tags.end());
            s.steps = background;
            return s;
        };
        if (!t.outline) {
            Scenario s = make(t.name, {});
            s.steps.insert(s.steps.end(), t.steps.begin(), t.steps.end());
            feature.scenarios.push_back(std::move(s));
            continue;
        }
        if (t.examples.empty()) {
            throw fail(t.line, "scenario outline without Examples: " + t.name);
        }
        for (const auto& ex : t.examples) {
            if (ex.table.size() < 2) {
                throw fail(t.line, "Examples without data rows: " + t.name);
            }
            const auto& header = ex.table.front();
            for (std::size_t r = 1; r < ex.table.size(); ++r) {
                const auto& row = ex.table[r];
                if (row.size() != header.size()) {
                    throw fail(t.line, "Examples row with " + std::to_string(row.size()) + " cells, header has " +
                                           std::to_string(header.size()));
                }
                Scenario s = make(substitute(t.name, header, row) + " (example " + std::to_string(r) + ")", ex.tags);
                for (Step step : t.steps) {
                    step.text = substitute(step.text, header, row);
                    step.doc_string = substitute(step.doc_string, header, row);
                    for (auto& table_row : step.table) {
                        for (auto& cell : table_row) {
                            cell = substitute(cell, header, row);
                        }
                    }
                    s.steps.push_back(std::move(step));
                }
                feature.scenarios.push_back(std::move(s));
            }
        }
    }
    return feature;
}

std::vector<std::filesystem::path> find_features(const std::filesystem::path& dir) {
    std::vector<std::filesystem::path> files;
    for (const auto& entry : std::filesystem::recursive_directory_iterator(dir)) {
        if (entry.is_regular_file() && entry.path().extension() == ".feature") {
            files.push_back(entry.path());
        }
    }
    std::sort(files.begin(), files.end());
    return files;
}

}  // namespace fileem::gherkin
