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

}  // namespace fileem::app_info
