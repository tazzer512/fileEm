#include "core/os.h"

#include <cstdlib>
#include <system_error>

#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#endif

namespace fileem::os {

namespace fs = std::filesystem;

std::string env(const char* name) {
#ifdef _WIN32
    char* value = nullptr;
    std::size_t len = 0;
    if (_dupenv_s(&value, &len, name) != 0 || value == nullptr) {
        return "";
    }
    std::string out(value);
    std::free(value);
    return out;
#else
    const char* value = std::getenv(name);
    return value != nullptr ? value : "";
#endif
}

bool on_path(std::string_view program) {
    const std::string path = env("PATH");
    if (path.empty()) {
        return false;
    }
#ifdef _WIN32
    const char separator = ';';
#else
    const char separator = ':';
#endif
    std::size_t start = 0;
    while (start <= path.size()) {
        const auto end = path.find(separator, start);
        const std::string dir = path.substr(start, end == std::string::npos ? std::string::npos : end - start);
        if (!dir.empty()) {
            std::error_code ec;
            const fs::path candidate = fs::path(dir) / fs::path(std::string(program));
            if (fs::is_regular_file(candidate, ec) && !ec) {
#ifdef _WIN32
                if (_waccess(candidate.c_str(), 0) == 0) {
                    return true;
                }
#else
                if (::access(candidate.c_str(), X_OK) == 0) {
                    return true;
                }
#endif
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
#ifdef _WIN32
    const std::string profile = env("USERPROFILE");
    if (!profile.empty()) {
        return fs::path(profile);
    }
#endif
    const std::string h = env("HOME");
    return h.empty() ? fs::path() : fs::path(h);
}

fs::path config_dir() {
    const std::string forced = env("FILEEM_CONFIG_DIR");
    if (!forced.empty()) {
        return fs::path(forced);
    }
    if (is_windows()) {
        const std::string app_data = env("APPDATA");
        return (!app_data.empty() ? fs::path(app_data) : home()) / "fileEm";
    }
    if (is_mac()) {
        return home() / "Library" / "Application Support" / "fileEm";
    }
    const std::string xdg = env("XDG_CONFIG_HOME");
    const fs::path base = !xdg.empty() ? fs::path(xdg) : home() / ".config";
    return base / "fileem";
}

}  // namespace fileem::os
