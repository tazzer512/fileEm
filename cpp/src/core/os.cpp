#include "core/os.h"

#include <cstdlib>
#include <system_error>

#include <unistd.h>

namespace fileem::os {

namespace fs = std::filesystem;

std::string env(const char* name) {
    const char* value = std::getenv(name);
    return value != nullptr ? value : "";
}

bool on_path(std::string_view program) {
    const std::string path = env("PATH");
    if (path.empty()) {
        return false;
    }
    const char separator = ':';
    std::size_t start = 0;
    while (start <= path.size()) {
        const auto end = path.find(separator, start);
        const std::string dir = path.substr(start, end == std::string::npos ? std::string::npos : end - start);
        if (!dir.empty()) {
            std::error_code ec;
            const fs::path candidate = fs::path(dir) / fs::path(std::string(program));
            if (fs::is_regular_file(candidate, ec) && !ec) {
                if (::access(candidate.c_str(), X_OK) == 0) {
                    return true;
                }
            }
        }
        if (end == std::string::npos) {
            break;
        }
        start = end + 1;
    }
    return false;
}

fs::path home() {
    const std::string h = env("HOME");
    return h.empty() ? fs::path() : fs::path(h);
}

fs::path config_dir() {
    const std::string forced = env("FILEEM_CONFIG_DIR");
    if (!forced.empty()) {
        return fs::path(forced);
    }
    if (is_mac()) {
        return home() / "Library" / "Application Support" / "fileEm";
    }
    const std::string xdg = env("XDG_CONFIG_HOME");
    const fs::path base = !xdg.empty() ? fs::path(xdg) : home() / ".config";
    return base / "fileem";
}

}  // namespace fileem::os
