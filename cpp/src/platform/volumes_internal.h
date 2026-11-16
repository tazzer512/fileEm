#pragma once
// What volumes.cpp needs from the per-OS files (volumes_posix.cpp, volumes_win.cpp).
#include <vector>

#include "platform/volumes.h"

namespace fileem::platform::volumes {

/// The real size lookup (blocks as long as the OS blocks).
StoreInfo system_store_info(const std::filesystem::path& root);
/// The volume list of this OS, sizes through `lookup`.
std::vector<Volume> list_system(StoreLookup& lookup);

}  // namespace fileem::platform::volumes
