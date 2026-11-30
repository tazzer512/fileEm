#include "core/fs_util.h"

#include <algorithm>
#include <string>
#include <vector>

#include "core/os.h"
#include "core/text.h"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace fileem::fs_util {

namespace fs = std::filesystem;

#ifdef _WIN32
// The standard conversions throw on an unpaired surrogate (a legal NTFS name) or on bytes that are not UTF-8 (a URI
// from another program): Windows' own converters put U+FFFD there instead.
std::string to_utf8(const fs::path& p) {
    const std::wstring& w = p.native();
    if (w.empty()) {
        return {};
    }
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    std::string out(static_cast<std::size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), out.data(), n, nullptr, nullptr);
    return out;
}

fs::path from_utf8(std::string_view s) {
    if (s.empty()) {
        return {};
    }
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring out(static_cast<std::size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), n);
    return fs::path(std::move(out));
}
#else
std::string to_utf8(const fs::path& p) {
    return p.native();  // the bytes as they are
}

fs::path from_utf8(std::string_view s) {
    return fs::path(std::string(s));
}
#endif

std::string display_name(const fs::path& p) {
    fs::path name = p.filename();
    if (name.empty() && p.has_relative_path()) {
        name = p.parent_path().filename();  // "dir/": the name before the trailing separator
    }
    return to_utf8(name.empty() ? p : name);
}

bool is_hidden(const fs::path& p) {
#ifdef _WIN32
    const DWORD attributes = GetFileAttributesW(p.c_str());
    return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_HIDDEN) != 0;
#else
    const std::string name = to_utf8(p.filename());
    return !name.empty() && name[0] == '.';
#endif
}

bool is_junction(const fs::path& p) {
#ifdef _WIN32
    const DWORD attributes = GetFileAttributesW(p.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & FILE_ATTRIBUTE_REPARSE_POINT) == 0) {
        return false;
    }
    // only a mount point (junction) counts: OneDrive placeholders and other reparse points are folders
    WIN32_FIND_DATAW data;
    const HANDLE find = FindFirstFileW(p.c_str(), &data);
    if (find == INVALID_HANDLE_VALUE) {
        return false;
    }
    FindClose(find);
    return (data.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0 && data.dwReserved0 == IO_REPARSE_TAG_MOUNT_POINT;
#else
    (void)p;
    return false;
#endif
}

namespace {

bool same_part(const fs::path& a, const fs::path& b) {
    if (!os::is_windows()) {
        return a == b;
    }
    return text::to_lower(to_utf8(a)) == text::to_lower(to_utf8(b));
}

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
        if (!same_part(t[i], f[i])) {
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
    return validate_name(name, os::is_windows());
}

std::optional<std::string> validate_name(std::string_view name, bool windows_rules) {
    if (text::is_blank(name)) {
        return "The name cannot be empty.";
    }
    if (name == "." || name == "..") {
        return "\"" + std::string(name) + "\" is not a valid name.";
    }
    if (name.find('/') != std::string_view::npos || name.find('\0') != std::string_view::npos) {
        return "A name cannot contain \"/\".";
    }
    if (windows_rules) {
        if (name.find_first_of("\\:*?\"<>|") != std::string_view::npos) {
            return "A name cannot contain any of these characters: \\ / : * ? \" < > |";
        }
        if (name.back() == '.' || name.back() == ' ') {
            return "A name cannot end with a dot or a space.";
        }
        for (const char c : name) {
            if (static_cast<unsigned char>(c) < 32) {
                return "A name cannot contain control characters.";
            }
        }
        const auto dot = name.find('.');
        const std::string stem(dot == std::string_view::npos ? name : name.substr(0, dot));
        // device names Windows reserves, with or without an extension; COM1-9 and LPT1-9 also
        // with the superscript digits
        const auto cps = text::decode(text::strip(stem));
        std::string upper;
        for (const char32_t c : cps) {
            text::append(upper, text::to_upper(c));
        }
        bool reserved = upper == "CON" || upper == "PRN" || upper == "AUX" || upper == "NUL";
        if (!reserved && cps.size() == 4 && (upper.compare(0, 3, "COM") == 0 || upper.compare(0, 3, "LPT") == 0)) {
            const char32_t d = cps[3];
            reserved = (d >= '0' && d <= '9') || d == 0xB9 || d == 0xB2 || d == 0xB3;
        }
        if (reserved) {
            return "\"" + stem + "\" is reserved by Windows and cannot be used as a name.";
        }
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
