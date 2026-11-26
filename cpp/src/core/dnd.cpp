#include "core/dnd.h"

#include "core/fs_util.h"

namespace fileem::dnd {

std::filesystem::path clean(const std::filesystem::path& p) {
    std::filesystem::path out = p.lexically_normal();
    if (!out.has_filename() && out.has_relative_path()) {
        out = out.parent_path();  // "/x/dir/" -> "/x/dir"
    }
    out.make_preferred();
    return out;
}

bool can_drop(const std::vector<std::filesystem::path>& files, const std::filesystem::path& target) {
    if (target.empty() || files.empty()) {
        return false;
    }
    bool all_in_target = true;
    for (const auto& dropped : files) {
        const auto f = clean(dropped);
        if (fs_util::is_same_or_inside(target, f)) {
            return false;
        }
        const auto parent = f.parent_path();  // same rule as is_same_or_inside: normalized, case-insensitive on Windows
        if (!(fs_util::is_same_or_inside(target, parent) && fs_util::is_same_or_inside(parent, target))) {
            all_in_target = false;
        }
    }
    return !all_in_target;
}

}  // namespace fileem::dnd
