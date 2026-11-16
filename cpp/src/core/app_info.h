#pragma once

#include <string_view>

namespace fileem::app_info {

/// The version, like "0.1.0": the pom's app.version, shared with the Java and Rust apps.
std::string_view version();

/// The build date (yyyy-mm-dd, UTC), the day CMake configured the build.
std::string_view build_date();

/// The desktop/app id (launcher entry, dock icon grouping, Windows AppUserModelID).
std::string_view app_id();

}  // namespace fileem::app_info
