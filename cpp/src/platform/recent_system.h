#pragma once
// The desktop's list of recently used files (C++ only), for the tree's Recent files section: on Linux and the BSDs
// freedesktop's recently-used.xbel ($XDG_DATA_HOME, else ~/.local/share), which GNOME and KDE Plasma apps write.
// Windows and macOS give none yet. Reads files and checks that each one still exists: call it off the UI thread.

#include <functional>
#include <vector>

#include "core/recent_files.h"

namespace fileem::platform::recent_system {

/// The desktop's recent files that still exist (regular files), as the list has them.
std::vector<RecentEntry> read();

/// Tests: what read() returns instead of the desktop's list (never the user's real one); null restores it.
using Reader = std::function<std::vector<RecentEntry>()>;
void set_reader_for_tests(Reader reader);

}  // namespace fileem::platform::recent_system
