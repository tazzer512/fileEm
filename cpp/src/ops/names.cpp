#include "ops/names.h"

#include "core/fs_util.h"
#include "core/text.h"
#include "ops/fs_ops.h"

namespace fileem::ops::names {

namespace fs = std::filesystem;

namespace {

/// Whether both paths are the same directory entry (a case-only rename target on a
/// case-insensitive drive), links not followed.
bool same_entry(const fs::path& a, const fs::path& b) {
    std::error_code ec;
    const auto sa = fs::symlink_status(a, ec);
    if (ec || sa.type() == fs::file_type::symlink || sa.type() == fs::file_type::not_found) {
        return a == b;
    }
    return sys::same_file(a, b);
}

}  // namespace

std::optional<std::string> name_problem(const fs::path& dir, std::string_view name,
                                        const std::optional<fs::path>& current) {
    const std::string trimmed = text::trim(name);
    if (auto problem = fs_util::validate_name(trimmed)) {
        return problem;
    }
    const fs::path target = dir / fs_util::from_utf8(trimmed);
    const bool taken = sys::exists_nofollow(target);
    const bool itself = current && (*current == target || same_entry(*current, target));
    if (taken && !itself) {
        return "An item named \"" + trimmed + "\" already exists.";
    }
    return std::nullopt;
}

fs::path rename(const fs::path& src, std::string_view new_name) {
    const std::string trimmed = text::trim(new_name);
    if (auto problem = fs_util::validate_name(trimmed)) {
        throw IoError(*problem);
    }
    fs::path target = src;
    target.replace_filename(fs_util::from_utf8(trimmed));
    if (target == src) {
        return target;
    }
    if (sys::exists_nofollow(target) && same_entry(src, target)) {
        fs::path tmp_wanted = src;
        tmp_wanted.replace_filename(fs_util::from_utf8(trimmed + ".renaming"));
        const fs::path tmp = fs_util::unique_name(tmp_wanted, false);
        sys::rename_noreplace(src, tmp);
        try {
            sys::rename_noreplace(tmp, target);
        } catch (...) {
            try {
                sys::rename_noreplace(tmp, src);
            } catch (const IoError&) {
                // leave it under the temp name rather than lose it
            }
            throw;
        }
        return target;
    }
    sys::rename_noreplace(src, target);
    return target;
}

std::string suggest_name(const fs::path& dir, std::string_view wanted) {
    return fs_util::display_name(fs_util::unique_name(dir / fs_util::from_utf8(wanted), false));
}

fs::path create_folder(const fs::path& dir, std::string_view name) {
    const fs::path p = dir / fs_util::from_utf8(text::trim(name));
    sys::create_directory(p);
    return p;
}

fs::path create_file(const fs::path& dir, std::string_view name) {
    const fs::path p = dir / fs_util::from_utf8(text::trim(name));
    sys::create_file_exclusive(p);
    return p;
}

}  // namespace fileem::ops::names
