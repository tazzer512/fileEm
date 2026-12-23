#include "core/fs_util.h"

#include <algorithm>
#include <stdexcept>
#include <string>
#include <vector>

#include "core/os.h"
#include "core/text.h"


namespace fileem::fs_util {

namespace fs = std::filesystem;

std::string to_utf8(const fs::path& p) {
    return p.native();  // the bytes as they are
}

fs::path from_utf8(std::string_view s) {
    return fs::path(std::string(s));
}

std::string display_name(const fs::path& p) {
    fs::path name = p.filename();
    if (name.empty() && p.has_relative_path()) {
        name = p.parent_path().filename();  // "dir/": the name before the trailing separator
    }
    return to_utf8(name.empty() ? p : name);
}

bool is_hidden(const fs::path& p) {
    const std::string name = to_utf8(p.filename());
    return !name.empty() && name[0] == '.';
}

namespace {

std::vector<fs::path> parts(const fs::path& p) {
    std::error_code ec;
    fs::path abs = fs::absolute(p, ec);
    if (ec) {
        abs = p;
    }
    std::vector<fs::path> out;
    for (const auto& part : abs.lexically_normal()) {
        if (!part.empty()) {
            out.push_back(part);
        }
    }
    return out;
}

bool exists_nofollow(const fs::path& p) {
    std::error_code ec;
    const auto st = fs::symlink_status(p, ec);
    return !ec && st.type() != fs::file_type::not_found;
}

bool is_directory_nofollow(const fs::path& p) {
    std::error_code ec;
    const auto st = fs::symlink_status(p, ec);
    return !ec && st.type() == fs::file_type::directory;
}

}  // namespace

bool is_same_or_inside(const fs::path& target, const fs::path& folder) {
    const auto t = parts(target);
    const auto f = parts(folder);
    if (f.size() > t.size()) {
        return false;
    }
    for (std::size_t i = 0; i < f.size(); ++i) {
        if (t[i] != f[i]) {
            return false;
        }
    }
    return true;
}

fs::path unique_name(const fs::path& wanted, bool copy_suffix) {
    const std::string name = display_name(wanted);
    std::string base = name;
    std::string ext;
    const auto dot = name.rfind('.');
    if (dot != std::string::npos && dot > 0 && !is_directory_nofollow(wanted)) {
        base = name.substr(0, dot);
        ext = name.substr(dot);
    }
    const fs::path parent = wanted.parent_path();
    if (copy_suffix) {
        base += " - Copy";
        const fs::path first = parent / from_utf8(base + ext);
        if (!exists_nofollow(first)) {
            return first;
        }
    } else if (!exists_nofollow(wanted)) {
        return wanted;
    }
    for (int i = 2;; ++i) {
        const fs::path candidate = parent / from_utf8(base + " (" + std::to_string(i) + ")" + ext);
        if (!exists_nofollow(candidate)) {
            return candidate;
        }
    }
}

std::optional<std::string> validate_name(std::string_view name) {
    if (text::is_blank(name)) {
        return "The name cannot be empty.";
    }
    if (name == "." || name == "..") {
        return "\"" + std::string(name) + "\" is not a valid name.";
    }
    if (name.find('/') != std::string_view::npos || name.find('\0') != std::string_view::npos) {
        return "A name cannot contain \"/\".";
    }
    return std::nullopt;
}

namespace {

bool glob_match(const std::vector<char32_t>& pattern, const std::vector<char32_t>& s) {
    std::size_t p = 0;
    std::size_t i = 0;
    std::size_t star = std::string::npos;
    std::size_t mark = 0;
    while (i < s.size()) {
        if (p < pattern.size() && pattern[p] == U'*') {
            star = p++;
            mark = i;
        } else if (p < pattern.size() && (pattern[p] == U'?' || pattern[p] == s[i])) {
            ++p;
            ++i;
        } else if (star != std::string::npos) {
            p = star + 1;
            i = ++mark;
        } else {
            return false;
        }
    }
    while (p < pattern.size() && pattern[p] == U'*') {
        ++p;
    }
    return p == pattern.size();
}

std::vector<char32_t> folded(std::string_view s) {
    auto cps = text::decode(s);
    for (auto& c : cps) {
        c = text::fold(c);
    }
    return cps;
}

}  // namespace

bool is_regular_file(const std::filesystem::path& p) noexcept {
    std::error_code ec;
    return std::filesystem::is_regular_file(p, ec);
}

void require_regular_file(const std::filesystem::path& p) {
    std::error_code ec;
    const auto status = std::filesystem::status(p, ec);
    if (std::filesystem::is_regular_file(status)) {
        return;
    }
    if (ec) {
        throw std::runtime_error(ec.message());
    }
    throw std::runtime_error("it is a pipe, a device or another special file, which has no content to show.");
}

NameMatcher name_matcher(std::string_view filter) {
    if (text::is_blank(filter)) {
        return [](std::string_view) { return true; };
    }
    const std::string f = text::trim(filter);
    const auto pattern = folded(f);
    if (f.find('*') == std::string::npos && f.find('?') == std::string::npos) {
        return [pattern](std::string_view name) {
            const auto hay = folded(name);
            return std::search(hay.begin(), hay.end(), pattern.begin(), pattern.end()) != hay.end();
        };
    }
    return [pattern](std::string_view name) { return glob_match(pattern, folded(name)); };
}

}  // namespace fileem::fs_util
