#include "core/places.h"

#include <fstream>
#include <iterator>
#include <sstream>
#include <string_view>

#include "core/fs_util.h"
#include "core/os.h"

namespace fileem::places {

namespace fs = std::filesystem;

std::map<std::string, fs::path> parse_user_dirs(std::string_view text, const fs::path& home) {
    std::map<std::string, fs::path> out;
    std::istringstream lines{std::string(text)};
    std::string line;
    const std::string home_text = fs_util::to_utf8(home);
    while (std::getline(lines, line)) {
        // XDG_<NAME>_DIR="<value>" (leading and trailing blanks ignored, like the Java regex)
        const auto b = line.find_first_not_of(" \t\r");
        const auto e = line.find_last_not_of(" \t\r");
        if (b == std::string::npos) {
            continue;
        }
        const std::string s = line.substr(b, e - b + 1);
        if (s.rfind("XDG_", 0) != 0) {
            continue;
        }
        const auto eq = s.find("_DIR=\"");
        if (eq == std::string::npos || s.back() != '"' || s.size() < eq + 7) {
            continue;
        }
        const std::string name = s.substr(4, eq - 4);
        if (name.empty() || name.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_") !=
                                std::string::npos) {
            continue;
        }
        std::string value = s.substr(eq + 6, s.size() - eq - 7);
        for (std::size_t pos = value.find("$HOME"); pos != std::string::npos; pos = value.find("$HOME", pos)) {
            value.replace(pos, 5, home_text);
            pos += home_text.size();
        }
        if (!value.empty()) {
            out[name] = fs_util::from_utf8(value);
        }
    }
    return out;
}

Place home_place(const fs::path& home) {
    return {home, "Home", "mdi2h-home"};
}

std::vector<Place> quick_access(const fs::path& home) {
    std::map<std::string, fs::path> xdg;
    if (os::is_linux()) {
        std::ifstream in(home / ".config" / "user-dirs.dirs", std::ios::binary);
        if (in) {
            const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
            xdg = parse_user_dirs(text, home);
        }
    }
    std::vector<Place> out;
    out.push_back(home_place(home));
    struct Wanted {
        const char* key;
        const char* fallback;
        const char* icon;
    };
    static const Wanted wanted[] = {
        {"DESKTOP", "Desktop", "mdi2m-monitor"},     {"DOCUMENTS", "Documents", "mdi2f-file-document-multiple"},
        {"DOWNLOAD", "Downloads", "mdi2d-download"}, {"PICTURES", "Pictures", "mdi2i-image-multiple"},
        {"MUSIC", "Music", "mdi2m-music-box"},       {"VIDEOS", "Videos", "mdi2f-filmstrip-box-multiple"},
    };
    for (const Wanted& w : wanted) {
        const auto it = xdg.find(w.key);
        // macOS calls the videos folder Movies (like Java's FolderTree)
        const char* fallback = os::is_mac() && std::string_view(w.key) == "VIDEOS" ? "Movies" : w.fallback;
        const fs::path dir = it != xdg.end() ? it->second : home / fallback;
        std::error_code ec;
        if (dir != home && fs::is_directory(dir, ec)) {
            out.push_back({dir, fs_util::display_name(dir), w.icon});
        }
    }
    return out;
}

}  // namespace fileem::places
