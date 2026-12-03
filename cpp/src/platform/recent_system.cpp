#include "platform/recent_system.h"

#include <cstdlib>
#include <fstream>
#include <mutex>
#include <system_error>

#include "core/fs_util.h"

namespace fileem::platform::recent_system {

namespace {
std::mutex g_mutex;
Reader g_reader;
#if !defined(_WIN32) && !defined(__APPLE__)
constexpr std::uintmax_t MAX_XBEL_BYTES = 32u * 1024 * 1024;
#endif
}  // namespace

void set_reader_for_tests(Reader reader) {
    const std::lock_guard lock(g_mutex);
    g_reader = std::move(reader);
}

std::vector<RecentEntry> read() {
    {
        const std::lock_guard lock(g_mutex);
        if (g_reader) {
            return g_reader();
        }
    }
#if defined(_WIN32) || defined(__APPLE__)
    return {};
#else
    std::filesystem::path dir;
    if (const char* data = std::getenv("XDG_DATA_HOME"); data != nullptr && *data == '/') {
        dir = data;
    } else if (const char* home = std::getenv("HOME"); home != nullptr && *home == '/') {
        dir = std::filesystem::path(home) / ".local" / "share";
    } else {
        return {};
    }
    const std::filesystem::path file = dir / "recently-used.xbel";
    std::error_code ec;
    const auto size = std::filesystem::file_size(file, ec);
    if (ec || size > MAX_XBEL_BYTES) {
        return {};
    }
    std::ifstream in(file, std::ios::binary);
    std::string xml(static_cast<std::size_t>(size), '\0');
    in.read(xml.data(), static_cast<std::streamsize>(size));
    xml.resize(static_cast<std::size_t>(std::max<std::streamsize>(0, in.gcount())));
    std::vector<RecentEntry> out;
    for (RecentEntry& e : recent::parse_xbel(xml)) {
        if (std::filesystem::is_regular_file(e.path, ec)) {  // folders and files gone are left out
            out.push_back(std::move(e));
        }
    }
    return out;
#endif
}

}  // namespace fileem::platform::recent_system
