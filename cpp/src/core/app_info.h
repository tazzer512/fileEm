#pragma once

#include <string>
#include <string_view>

namespace fileem::app_info {

/// The version, like "0.1.0": the pom's app.version, shared with the Java and Rust apps.
std::string_view version();

/// The build date (yyyy-mm-dd, UTC), the day CMake configured the build.
std::string_view build_date();

/// The desktop/app id (launcher entry, dock icon grouping, Windows AppUserModelID).
std::string_view app_id();

/// What the About box says (Java's AppInfo.about): "Version <v>", "Built <date>", a blank line, then the toolkit and
/// the system, like "Qt 6.8.3" and "Ubuntu 26.04 (x86_64)".
std::string about(std::string_view qt_version, std::string_view system);

}  // namespace fileem::app_info
