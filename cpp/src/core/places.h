#pragma once
// The tree's Quick access folders: Home plus Desktop, Documents, Downloads, Pictures, Music and
// Videos, with the names of the user's language on Linux (read from ~/.config/user-dirs.dirs).

#include <filesystem>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace fileem::places {

struct Place {
    std::filesystem::path path;
    std::string label;  // the folder's own name ("Dokumente"), "Home" for the home folder
    std::string icon;   // the Java icon literal, kept for the icon milestone ("mdi2h-home")
};

/// The XDG_<NAME>_DIR="..." lines of a user-dirs.dirs text: NAME ("DOCUMENTS") -> folder, with
/// "$HOME" replaced.
std::map<std::string, std::filesystem::path> parse_user_dirs(std::string_view text, const std::filesystem::path& home);

/// Home first, then the user's folders that exist and are not the home folder itself. Reads the
/// file system: call it off the UI thread.
std::vector<Place> quick_access(const std::filesystem::path& home);

/// Just the Home entry (no file system access).
Place home_place(const std::filesystem::path& home);

}  // namespace fileem::places
