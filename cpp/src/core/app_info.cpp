#include "core/app_info.h"

#include "fileem/version.h"

namespace fileem::app_info {

std::string_view version() {
    return FILEEM_VERSION;
}

std::string_view build_date() {
    return FILEEM_BUILD_DATE;
}

std::string_view app_id() {
    return "com.fileem.FileEm";
}

std::string about(std::string_view qt_version, std::string_view system) {
    std::string s = "Version " + std::string(version());
    if (!build_date().empty()) {
        s += "\nBuilt " + std::string(build_date());
    }
    s += "\n\nQt " + std::string(qt_version.empty() ? "?" : qt_version) + "\n" + std::string(system);
    return s;
}

}  // namespace fileem::app_info
