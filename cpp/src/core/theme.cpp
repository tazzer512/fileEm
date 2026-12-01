#include "core/theme.h"
#include "core/chars.h"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstdio>

namespace fileem::theme {

namespace {

std::string_view trim(std::string_view s) {
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) {
        s.remove_prefix(1);
    }
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) {
        s.remove_suffix(1);
    }
    return s;
}

bool is_token_char(char c) {
    return std::isalnum(static_cast<unsigned char>(c)) || c == '-';
}

int hex(char c) {
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
}

/// Numbers separated by commas, as in "12, 34, 56, 0.5" (locale-free).
std::optional<std::vector<double>> numbers(std::string_view s) {
    std::vector<double> out;
    while (true) {
        const auto comma = s.find(',');
        const std::string_view part = trim(s.substr(0, comma));
        double v = 0;
        const auto [end, ec] = fileem::chars::from_chars(part.data(), part.data() + part.size(), v);
        if (part.empty() || ec != std::errc() || end != part.data() + part.size()) {
            return std::nullopt;
        }
        out.push_back(v);
        if (comma == std::string_view::npos) {
            return out;
        }
        s.remove_prefix(comma + 1);
    }
}

double linear(int channel) {
    const double v = channel / 255.0;
    return v <= 0.03928 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4);
}

double luminance(const Rgba& c) {
    return 0.2126 * linear(c.r) + 0.7152 * linear(c.g) + 0.0722 * linear(c.b);
}

}  // namespace

std::string_view id(Family f) {
    switch (f) {
        case Family::Windows:
            return "windows";
        case Family::MacOs:
            return "macos";
        case Family::Adwaita:
            return "adwaita";
        case Family::Aurora:
            return "aurora";
        case Family::Classic:
            break;
    }
    return "classic";
}

std::string_view label(Family f) {
    switch (f) {
        case Family::Windows:
            return "Windows 11";
        case Family::MacOs:
            return "macOS";
        case Family::Adwaita:
            return "Adwaita (GNOME)";
        case Family::Aurora:
            return "Aurora";
        case Family::Classic:
            break;
    }
    return "Classic";
}

Family by_id(std::string_view wanted) {
    for (Family f : kFamilies) {
        if (id(f) == wanted) {
            return f;
        }
    }
    return Family::Classic;
}

std::vector<std::string> sheets(Family f, bool dark) {
    if (f == Family::Classic) {
        return {};
    }
    const std::string base(id(f));
    return {base + ".qss", base + (dark ? "-dark.colors" : "-light.colors")};
}

std::optional<Rgba> parse_color(std::string_view text) {
    text = trim(text);
    if (text.rfind("qlineargradient(", 0) == 0) {  // a gradient counts as its first stop (contrast checks)
        const auto stop = text.find("stop:");
        if (stop == std::string_view::npos) {
            return std::nullopt;
        }
        std::string_view rest = trim(text.substr(stop + 5));
        const auto space = rest.find_first_of(" \t");
        if (space == std::string_view::npos) {
            return std::nullopt;
        }
        rest = trim(rest.substr(space));
        // the colour runs to the next ", stop:" or the closing parenthesis
        auto end = rest.find(", stop:");
        if (end == std::string_view::npos) {
            end = rest.rfind(')');
        }
        return parse_color(rest.substr(0, end));
    }
    if (!text.empty() && text.front() == '#') {
        const std::string_view digits = text.substr(1);
        if (digits.size() != 3 && digits.size() != 6) {
            return std::nullopt;
        }
        std::array<int, 6> d{};
        for (std::size_t i = 0; i < digits.size(); ++i) {
            d[i] = hex(digits[i]);
            if (d[i] < 0) {
                return std::nullopt;
            }
        }
        if (digits.size() == 3) {
            return Rgba{d[0] * 17, d[1] * 17, d[2] * 17, 1.0};
        }
        return Rgba{d[0] * 16 + d[1], d[2] * 16 + d[3], d[4] * 16 + d[5], 1.0};
    }
    const bool with_alpha = text.rfind("rgba(", 0) == 0;
    if ((with_alpha || text.rfind("rgb(", 0) == 0) && text.back() == ')') {
        const std::string_view inner = text.substr(with_alpha ? 5 : 4, text.size() - (with_alpha ? 6 : 5));
        const auto n = numbers(inner);
        if (!n || n->size() != (with_alpha ? 4u : 3u)) {
            return std::nullopt;
        }
        for (std::size_t i = 0; i < 3; ++i) {
            if ((*n)[i] < 0 || (*n)[i] > 255) {
                return std::nullopt;
            }
        }
        const double a = with_alpha ? (*n)[3] : 1.0;
        if (a < 0 || a > 1) {
            return std::nullopt;
        }
        return Rgba{static_cast<int>((*n)[0]), static_cast<int>((*n)[1]), static_cast<int>((*n)[2]), a};
    }
    return std::nullopt;
}

std::map<std::string, std::string> parse_colors(std::string_view text, std::vector<std::string>* errors) {
    std::map<std::string, std::string> out;
    // block comments first: they may span lines
    std::string clean;
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (text.compare(i, 2, "/*") == 0) {
            const auto end = text.find("*/", i + 2);
            if (end == std::string_view::npos) {
                if (errors != nullptr) {
                    errors->push_back("unclosed comment");
                }
                break;
            }
            i = end + 1;
            continue;
        }
        clean += text[i];
    }
    std::size_t start = 0;
    int line_no = 0;
    while (start <= clean.size()) {
        const auto nl = clean.find('\n', start);
        std::string_view line(clean.data() + start, (nl == std::string::npos ? clean.size() : nl) - start);
        ++line_no;
        start = nl == std::string::npos ? clean.size() + 1 : nl + 1;
        if (const auto c = line.find("//"); c != std::string_view::npos) {
            line = line.substr(0, c);
        }
        line = trim(line);
        if (line.empty()) {
            continue;
        }
        const auto colon = line.find(':');
        std::string_view name = colon == std::string_view::npos ? line : trim(line.substr(0, colon));
        std::string_view value = colon == std::string_view::npos ? std::string_view() : trim(line.substr(colon + 1));
        if (!value.empty() && value.back() == ';') {
            value = trim(value.substr(0, value.size() - 1));
        }
        const bool name_ok = !name.empty() && std::all_of(name.begin(), name.end(), is_token_char);
        if (colon == std::string_view::npos || !name_ok || !parse_color(value)) {
            if (errors != nullptr) {
                errors->push_back("line " + std::to_string(line_no) + ": " + std::string(line));
            }
            continue;
        }
        out[std::string(name)] = std::string(value);
    }
    return out;
}

std::set<std::string> tokens_used(std::string_view sheet) {
    std::set<std::string> out;
    for (std::size_t i = 0; i < sheet.size(); ++i) {
        if (sheet[i] != '@') {
            continue;
        }
        std::size_t j = i + 1;
        while (j < sheet.size() && is_token_char(sheet[j])) {
            ++j;
        }
        if (j > i + 1) {
            out.emplace(sheet.substr(i + 1, j - i - 1));
        }
        i = j - 1;
    }
    return out;
}

std::string fill(std::string_view sheet, const std::map<std::string, std::string>& colors,
                 std::set<std::string>* missing) {
    std::string out;
    out.reserve(sheet.size() + sheet.size() / 4);
    for (std::size_t i = 0; i < sheet.size(); ++i) {
        if (sheet[i] != '@') {
            out += sheet[i];
            continue;
        }
        std::size_t j = i + 1;
        while (j < sheet.size() && is_token_char(sheet[j])) {
            ++j;
        }
        const std::string name(sheet.substr(i + 1, j - i - 1));
        const auto it = colors.find(name);
        if (name.empty() || it == colors.end()) {
            if (!name.empty() && missing != nullptr) {
                missing->insert(name);
            }
            out.append(sheet.substr(i, j - i));
        } else {
            out += it->second;
        }
        i = j - 1;
    }
    return out;
}

Rgba over(const Rgba& top, const Rgba& under) {
    const auto mix = [&](int t, int u) { return static_cast<int>(std::lround(t * top.a + u * (1.0 - top.a))); };
    return {mix(top.r, under.r), mix(top.g, under.g), mix(top.b, under.b), 1.0};
}

double contrast(const Rgba& a, const Rgba& b) {
    const double x = luminance(a) + 0.05;
    const double y = luminance(b) + 0.05;
    return std::max(x, y) / std::min(x, y);
}

const std::vector<std::pair<std::string, std::string>>& text_pairs() {
    // the text colours and the surfaces the shape sheets draw them on
    static const std::vector<std::pair<std::string, std::string>> pairs = {
        {"text", "window"},  {"text", "toolbar"},       {"text", "tabbar"},
        {"text", "tab-active"}, {"text", "base"},        {"text", "sidebar"},
        {"text", "status"},  {"text", "field"},          {"muted", "base"},
        {"muted", "status"}, {"accent-text", "base"},    {"selection-text", "selection-focused"},
        {"text", "selection"}, {"text", "hover"},
    };
    return pairs;
}

std::vector<std::string> low_contrast(const std::map<std::string, std::string>& colors, bool dark, double min) {
    std::vector<std::string> out;
    const Rgba paper = dark ? Rgba{0, 0, 0, 1.0} : Rgba{255, 255, 255, 1.0};
    const auto color = [&](const std::string& name) -> std::optional<Rgba> {
        const auto it = colors.find(name);
        return it == colors.end() ? std::nullopt : parse_color(it->second);
    };
    const auto window = color("window");
    const Rgba under = window ? over(*window, paper) : paper;
    for (const auto& [fg_name, bg_name] : text_pairs()) {
        const auto fg = color(fg_name);
        const auto bg = color(bg_name);
        if (!fg || !bg) {
            out.push_back(fg_name + " on " + bg_name + ": missing");
            continue;
        }
        const Rgba back = over(*bg, under);
        const double ratio = contrast(over(*fg, back), back);
        if (ratio < min) {
            char text[16];
            std::snprintf(text, sizeof text, "%.2f", ratio);
            out.push_back(fg_name + " on " + bg_name + ": " + text);
        }
    }
    return out;
}

}  // namespace fileem::theme
