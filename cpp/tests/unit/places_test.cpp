// Tests of the Quick access folders (Java FolderTree.xdgUserDirs / quickAccess).
#include "core/places.h"

#include "core/os.h"

#include <catch2/catch_test_macros.hpp>

#include "temp_dir.h"

using namespace fileem;
using fileem::testing::TempDir;
namespace fs = std::filesystem;

TEST_CASE("user-dirs.dirs lines name the folders, $HOME is replaced", "[places]") {
    const auto dirs = places::parse_user_dirs(
        "# comment\nXDG_DOCUMENTS_DIR=\"$HOME/Dokumente\"\n  XDG_MUSIC_DIR=\"/data/music\"  "
        "\nXDG_BAD_DIR=nope\nxdg_lower=\"x\"\n",
        "/home/u");
    CHECK(dirs.size() == 2);
    CHECK(dirs.at("DOCUMENTS") == fs::path("/home/u/Dokumente"));
    CHECK(dirs.at("MUSIC") == fs::path("/data/music"));
}

TEST_CASE("quick access: home, then the user's folders that exist", "[places]") {
    TempDir home;
    fs::create_directories(home / "Desktop");
    fs::create_directories(home / "Dokumente");
    fs::create_directories(home / "Downloads");
    fs::create_directories(home / ".config");
    fileem::testing::write_file(home / ".config" / "user-dirs.dirs", "XDG_DOCUMENTS_DIR=\"$HOME/Dokumente\"\n");
    fileem::testing::write_file(home / "Music", "a file, not a folder");
    const auto found = places::quick_access(home.path());
    std::vector<std::string> names;
    for (const auto& p : found) {
        names.push_back(p.label);
    }
#if defined(__linux__)
    CHECK(names == std::vector<std::string>{"Home", "Desktop", "Dokumente", "Downloads"});
#elif defined(__APPLE__)
    CHECK(names == std::vector<std::string>{"Home", "Desktop", "Downloads"});  // no user-dirs.dirs on macOS
#else
    CHECK(names.front() == "Home");
#endif
    CHECK(found.front().path == home.path());
}

TEST_CASE("the videos folder is Movies on macOS and Videos elsewhere", "[places]") {
    TempDir home;
    fs::create_directories(home / "Movies");
    fs::create_directories(home / "Videos");
    const auto found = places::quick_access(home.path());
    REQUIRE(found.size() == 2);
    CHECK(found[1].label == (fileem::os::is_mac() ? "Movies" : "Videos"));
}

TEST_CASE("a user folder that is the home folder itself is not listed twice", "[places]") {
    TempDir home;
    fileem::testing::write_file(home / "user-dirs-placeholder");
    fs::create_directories(home / ".config");
    fileem::testing::write_file(home / ".config" / "user-dirs.dirs", "XDG_DESKTOP_DIR=\"$HOME\"\n");
    CHECK(places::quick_access(home.path()).size() == 1);
}
