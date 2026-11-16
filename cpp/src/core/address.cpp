#include "core/address.h"

#include <algorithm>

#include "core/fs_util.h"
#include "core/text.h"

namespace fileem::address {

namespace fs = std::filesystem;

fs::path normalize(const fs::path& p) {
    fs::path n = fs::absolute(p).lexically_normal();
    if (!n.has_filename() && n.has_relative_path()) {
        n = n.parent_path();  // "dir/" -> "dir"
    }
    return n;
}

std::vector<Crumb> crumbs(const fs::path& p) {
    std::vector<fs::path> chain;
    for (fs::path cur = p; !cur.empty();) {
        chain.push_back(cur);
        fs::path parent = cur.parent_path();
        if (parent == cur) {
            break;
        }
        cur = std::move(parent);
    }
    std::reverse(chain.begin(), chain.end());
    std::vector<Crumb> out;
    for (const fs::path& segment : chain) {
        Crumb c;
        c.path = segment;
        const fs::path name = segment.filename();
        if (name.empty() || name == ".") {
            c.drive = true;
            std::string label = fs_util::to_utf8(segment);
            while (!label.empty() && (label.back() == '/' || label.back() == '\\')) {
                label.pop_back();
            }
            c.label = label;
        } else {
            c.label = fs_util::to_utf8(name);
        }
        out.push_back(std::move(c));
    }
    return out;
}

std::optional<fs::path> resolve(std::string_view text, const std::optional<fs::path>& current, const fs::path& home) {
    const std::string trimmed = text::trim(text);
    if (trimmed.empty()) {
        return std::nullopt;
    }
    fs::path target;
    if (trimmed == "~" || trimmed.rfind("~/", 0) == 0 || trimmed.rfind("~\\", 0) == 0) {
        std::string rest = trimmed.substr(1);
        while (!rest.empty() && (rest.front() == '/' || rest.front() == '\\')) {
            rest.erase(rest.begin());
        }
        target = rest.empty() ? home : home / fs_util::from_utf8(rest);
    } else {
        target = fs_util::from_utf8(trimmed);
    }
    if (!target.is_absolute() && current) {
        target = *current / target;
    }
    return normalize(target);
}

}  // namespace fileem::address
