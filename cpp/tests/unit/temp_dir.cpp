#include "temp_dir.h"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace fileem::testing {

void make_hidden(const std::filesystem::path& p) {
#ifdef _WIN32
    ::SetFileAttributesW(p.c_str(), ::GetFileAttributesW(p.c_str()) | FILE_ATTRIBUTE_HIDDEN);
#else
    (void)p;
#endif
}

}  // namespace fileem::testing
