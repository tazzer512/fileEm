#include "core/folder_summary.h"

#include <algorithm>
#include <system_error>

#include "core/formats.h"
#include "core/fs_util.h"
#include "core/text.h"

namespace fileem::folder_summary {

namespace fs = std::filesystem;

namespace {

void keep_large(std::vector<LargeFile>& largest, const fs::path& path, std::uint64_t bytes, const fs::path& folder) {
    if (bytes == 0 || (largest.size() == LARGEST && bytes <= largest.back().bytes)) {
        return;
    }
    const auto at = std::upper_bound(largest.begin(), largest.end(), bytes,
                                     [](std::uint64_t b, const LargeFile& f) { return b > f.bytes; });
    largest.insert(at, {path.lexically_relative(folder), bytes});
    if (largest.size() > LARGEST) {
        largest.pop_back();
    }
}

std::string counted(std::uint64_t n, const char* one, const char* more) {
    return formats::count(static_cast<std::int64_t>(n)) + " " + (n == 1 ? one : more);
}

/// A name on one line, the middle of a long one left out.
std::string short_name(const fs::path& path) {
    std::string name = fs_util::to_utf8(path);
    for (char& c : name) {
        if (static_cast<unsigned char>(c) < 0x20) {
            c = ' ';
        }
    }
    std::vector<std::size_t> starts;
    for (std::size_t pos = 0; pos < name.size();) {
        starts.push_back(pos);
        static_cast<void>(text::next(name, pos));
    }
    constexpr std::size_t kMost = 60;
    if (starts.size() <= kMost) {
        return name;
    }
    return name.substr(0, starts[kMost / 2 - 1]) + "…" + name.substr(starts[starts.size() - kMost / 2]);
}

}  // namespace

Summary summarise(const fs::path& folder, const std::stop_token& stop, const std::function<void(const Summary&)>& report,
                  const Limits& limits) {
    Summary s;
    const auto start = std::chrono::steady_clock::now();
    auto last = start;
    std::vector<fs::path> todo{folder};
    while (!todo.empty()) {
        const fs::path dir = std::move(todo.back());
        todo.pop_back();
        const bool top = dir == folder;
        std::error_code ec;
        fs::directory_iterator it(dir, ec);
        if (ec) {
            if (top) {
                throw fs::filesystem_error("cannot open folder", dir, ec);
            }
            ++s.unreadable;
            continue;
        }
        for (; it != fs::directory_iterator(); it.increment(ec)) {
            if (ec) {
                break;
            }
            if (stop.stop_requested()) {
                return s;
            }
            const auto now = std::chrono::steady_clock::now();
            if (s.all.files + s.all.folders >= limits.items || now - start >= limits.time) {
                s.cut = true;
                return s;
            }
            std::error_code item;
            const fs::file_type type = it->symlink_status(item).type();
            if (item) {
                continue;
            }
            if (type == fs::file_type::directory) {
                ++s.all.folders;
                s.direct_folders += top ? 1 : 0;
                todo.push_back(it->path());
            } else {
                ++s.all.files;
                s.direct_files += top ? 1 : 0;
                if (type == fs::file_type::regular) {
                    const std::uintmax_t size = it->file_size(item);
                    if (!item) {
                        s.all.bytes += size;
                        keep_large(s.largest, it->path(), size, folder);
                    }
                }
            }
            if (report && now - last >= std::chrono::milliseconds(300)) {
                last = now;
                s.counting = true;
                report(s);
                s.counting = false;
            }
        }
    }
    return s;
}

std::string to_text(const std::string& name, const Summary& s) {
    std::string out = name + "\nFolder\n\n";
    if (s.all.files + s.all.folders == 0) {
        return out + (s.counting ? "Counting…" : "Empty");
    }
    const std::string size = formats::size(static_cast<std::int64_t>(s.all.bytes));
    if (s.direct_folders == 0) {
        out += (s.cut ? "More than " : "") + counted(s.all.files, "file", "files") + " · " + size;
    } else {
        out += counted(s.direct_folders, "folder", "folders") + " and " + counted(s.direct_files, "file", "files") + "\n";
        out += std::string("With everything in its folders: ") + (s.cut ? "more than " : "") +
               counted(s.all.files, "file", "files") + " · " + size;
    }
    if (s.counting) {
        out += "\nCounting…";
    } else if (s.cut) {
        out += "\nToo much to count it all";
    }
    if (s.unreadable > 0) {
        out += "\n" + counted(s.unreadable, "folder", "folders") + " can't be opened";
    }
    if (!s.largest.empty() && s.all.files > 1) {
        out += "\n\nLargest files";
        for (const LargeFile& f : s.largest) {
            out += "\n" + short_name(f.path) + "   " + formats::size(static_cast<std::int64_t>(f.bytes));
        }
    }
    return out;
}

}  // namespace fileem::folder_summary
