#include "core/search_results.h"

#include <array>
#include <atomic>

#include "core/formats.h"
#include "core/fs_util.h"
#include "core/natural_order.h"

namespace fileem::search_results {

namespace {

std::string items(std::size_t n) {
    return formats::count(static_cast<std::int64_t>(n)) + (n == 1 ? " item" : " items");
}

}  // namespace

const char* title(Column column) {
    static constexpr std::array<const char*, kColumnCount> kTitles{"Name", "Folder", "Size", "Type", "Date modified"};
    return kTitles[static_cast<std::size_t>(column)];
}

int default_width(Column column) {
    static constexpr std::array<int, kColumnCount> kWidths{240, 300, 90, 140, 175};
    return kWidths[static_cast<std::size_t>(column)];
}

namespace {
std::atomic<std::uint64_t> g_folder_of_calls{0};
}  // namespace

std::uint64_t folder_of_calls() {
    return g_folder_of_calls.load();
}

std::string folder_of(const std::filesystem::path& root, const std::filesystem::path& result) {
    ++g_folder_of_calls;
    const std::filesystem::path parent = result.parent_path();
    if (parent.empty()) {
        return {};
    }
    if (!fs_util::is_same_or_inside(parent, root)) {
        return fs_util::to_utf8(parent);
    }
    const std::string rel = fs_util::to_utf8(parent.lexically_relative(root));
    return rel.empty() || rel == "." ? "." : rel;
}

bool less(Column column, const std::filesystem::path& root, const FileEntry& a, const FileEntry& b) {
    return less(column, Row(root, a), Row(root, b));
}

bool less(Column column, const Row& ra, const Row& rb) {
    const FileEntry& a = ra.entry;
    const FileEntry& b = rb.entry;
    switch (column) {
        case Column::Name:
            return natural_order::less(a.name(), b.name());
        case Column::Folder:
            return ra.folder < rb.folder;
        case Column::Size:
            return a.size() < b.size();  // a folder has none (-1): first
        case Column::Type:
            return natural_order::less(a.type(), b.type());
        case Column::Modified:
            if (!a.modified() || !b.modified()) {
                return !a.modified() && b.modified();
            }
            return *a.modified() < *b.modified();
    }
    return false;
}

std::string summary(std::size_t results, std::int64_t folders) {
    return items(results) + " found in " + formats::count(folders) + (folders == 1 ? " folder" : " folders");
}

std::string searching(const std::string& summary_text) {
    return "Searching\xE2\x80\xA6   " + summary_text;
}

std::string stopped(const std::string& summary_text) {
    return "Stopped.   " + summary_text;
}

std::string finished(const std::string& summary_text, bool complete, std::size_t results, std::int64_t seconds,
                     std::int64_t unreadable) {
    std::string text = summary_text;
    if (!complete && results >= kMaxResults) {
        text = "Stopped at " + formats::count(static_cast<std::int64_t>(kMaxResults)) +
               " items: use a narrower pattern.   " + text;
    }
    if (seconds > 0) {
        text += " (" + std::to_string(seconds) + " s)";
    }
    if (unreadable > 0) {
        text += "   \xC2\xB7   " + formats::count(unreadable) + " could not be read";
    }
    return text;
}

std::string removed(std::size_t gone, std::size_t left) {
    return items(gone) + " removed   \xC2\xB7   " + formats::count(static_cast<std::int64_t>(left)) + " left";
}

std::string failed(const std::filesystem::path& root, const std::string& message) {
    return "Cannot search " + fs_util::to_utf8(root) + ": " + message;
}

}  // namespace fileem::search_results
