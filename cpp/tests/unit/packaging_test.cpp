// The Linux packaging scripts (M16, like the Rust port's tests/packaging.rs): what the install and uninstall scenario
// doesn't reach. They run on a stand-in app folder in a temp folder, with XDG_DATA_HOME there: never the real ~/.local.
#include <catch2/catch_test_macros.hpp>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

#include "core/app_info.h"
#include "core/os.h"
#include "temp_dir.h"

using fileem::testing::TempDir;
namespace fs = std::filesystem;

#ifndef _WIN32

namespace {

const fs::path kScripts = fs::path(FILEEM_REPO_ROOT) / "cpp" / "packaging" / "linux";

struct Ran {
    int code;
    std::string output;
};

/// Runs `command` through the shell (the scripts are bash) and gives its exit code and output.
Ran shell(const std::string& command) {
    Ran r{-1, {}};
    FILE* p = ::popen((command + " 2>&1").c_str(), "r");
    REQUIRE(p != nullptr);
    char buf[4096];
    while (std::fgets(buf, sizeof buf, p) != nullptr) {
        r.output += buf;
    }
    const int status = ::pclose(p);
    r.code = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
    return r;
}

std::string quoted(const fs::path& p) {
    return "'" + p.string() + "'";
}

std::string read(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    std::ostringstream out;
    out << in.rdbuf();
    return out.str();
}

/// A folder shaped like make-dist.sh's: bin/fileem (a script) and a library.
fs::path stand_in(const fs::path& dir, const std::string& says = "stand-in") {
    fs::create_directories(dir / "bin");
    fs::create_directories(dir / "lib");
    std::ofstream(dir / "bin" / "fileem") << "#!/bin/sh\necho " << says << "\n";
    fs::permissions(dir / "bin" / "fileem", fs::perms::owner_all, fs::perm_options::add);
    std::ofstream(dir / "lib" / "libQt6Core.so.6") << "lib";
    return dir;
}

}  // namespace

TEST_CASE("install.sh refuses without an app folder and installs nothing", "[packaging]") {
    if (!fileem::os::is_linux()) {
        SKIP("the Linux packaging scripts");
    }
    TempDir tmp;
    const fs::path data = tmp.path() / "share";
    const Ran r = shell("XDG_DATA_HOME=" + quoted(data) + " FILEEM_DIST=" + quoted(tmp.path() / "missing") + " bash " +
                        quoted(kScripts / "install.sh"));
    CHECK(r.code != 0);
    CHECK(r.output.find("make-dist.sh") != std::string::npos);  // says how to build it
    CHECK_FALSE(fs::exists(data));
}

TEST_CASE("installing again replaces the app folder and leaves no temp copy", "[packaging]") {
    if (!fileem::os::is_linux()) {
        SKIP("the Linux packaging scripts");
    }
    TempDir tmp;
    const fs::path data = tmp.path() / "share";
    const std::string env = "XDG_DATA_HOME=" + quoted(data) + " FILEEM_DIST=" + quoted(tmp.path() / "dist") + " ";
    stand_in(tmp.path() / "dist", "first");
    std::ofstream(tmp.path() / "dist" / "lib" / "old.so") << "old";
    REQUIRE(shell(env + "bash " + quoted(kScripts / "install.sh")).code == 0);
    fs::remove(tmp.path() / "dist" / "lib" / "old.so");
    stand_in(tmp.path() / "dist", "second");
    REQUIRE(shell(env + "bash " + quoted(kScripts / "install.sh")).code == 0);
    CHECK(read(data / "fileem-cpp" / "bin" / "fileem").find("second") != std::string::npos);
    CHECK_FALSE(fs::exists(data / "fileem-cpp" / "lib" / "old.so"));  // a whole new folder, not merged
    CHECK_FALSE(fs::exists(data / "fileem-cpp.new"));
    // the Rust app's entry has the same name: the last install wins, and says where its app is
    const std::string entry = read(data / "applications" / (std::string(fileem::app_info::app_id()) + ".desktop"));
    CHECK(entry.find("Exec=\"" + (data / "fileem-cpp" / "bin" / "fileem").string() + "\" %f") != std::string::npos);
}

TEST_CASE("the .deb holds the app folder, the entry and the icons, owned by root, with the version", "[packaging]") {
    if (!fileem::os::is_linux()) {
        SKIP("the Linux packaging scripts");
    }
    if (shell("command -v dpkg-deb").code != 0) {
        SKIP("no dpkg-deb here");
    }
    TempDir tmp;
    stand_in(tmp.path() / "dist");
    const Ran made = shell("umask 002; FILEEM_DIST=" + quoted(tmp.path() / "dist") + " FILEEM_OUT=" +
                           quoted(tmp.path() / "out") + " bash " + quoted(kScripts / "make-deb.sh"));
    REQUIRE(made.code == 0);
    const fs::path deb = fs::path(made.output.substr(0, made.output.find('\n')));
    CHECK(deb.parent_path() == tmp.path() / "out");
    CHECK(deb.filename().string().rfind("fileem-qt_" + std::string(fileem::app_info::version()) + "_", 0) == 0);
    CHECK(shell("dpkg-deb -f " + quoted(deb) + " Package").output == "fileem-qt\n");
    CHECK(shell("dpkg-deb -f " + quoted(deb) + " Version").output == std::string(fileem::app_info::version()) + "\n");
    CHECK(shell("dpkg-deb -f " + quoted(deb) + " Conflicts").output == "fileem\n");  // the Rust app's package
    const std::string list = shell("dpkg-deb -c " + quoted(deb)).output;
    const std::string id(fileem::app_info::app_id());
    for (const std::string& path : {std::string("./opt/fileem-qt/bin/fileem"), std::string("./opt/fileem-qt/lib/libQt6Core.so.6"),
                                    "./usr/share/applications/" + id + ".desktop",
                                    "./usr/share/icons/hicolor/256x256/apps/" + id + ".png",
                                    std::string("./usr/bin/fileem-qt -> /opt/fileem-qt/bin/fileem")}) {
        INFO(path);
        CHECK(list.find(path) != std::string::npos);
    }
    CHECK(list.find("-rwxr-xr-x root/root") != std::string::npos);
    CHECK(list.find("drwxrwxr-x") == std::string::npos);  // directories 755 under a 002 umask too
    const fs::path x = tmp.path() / "x";
    REQUIRE(shell("dpkg-deb -x " + quoted(deb) + " " + quoted(x)).code == 0);
    CHECK(read(x / "usr/share/applications" / (id + ".desktop")).find("Exec=/opt/fileem-qt/bin/fileem %f") !=
          std::string::npos);
}

TEST_CASE("the macOS bundle carries the app id and version", "[packaging]") {
    // the Dock, Finder and the Rust app's bundle know fileEm by this id: Info.plist must not drift from app_id()
    const std::string cmake = read(fs::path(FILEEM_REPO_ROOT) / "cpp" / "src" / "app" / "CMakeLists.txt");
    CHECK(cmake.find("set(FILEEM_APP_ID \"" + std::string(fileem::app_info::app_id()) + "\")") != std::string::npos);
    const std::string plist = read(fs::path(FILEEM_REPO_ROOT) / "cpp" / "src" / "app" / "macos" / "Info.plist.in");
    CHECK(plist.find("<key>CFBundleIdentifier</key><string>@FILEEM_APP_ID@</string>") != std::string::npos);
    CHECK(plist.find("<key>CFBundleShortVersionString</key><string>@PROJECT_VERSION@</string>") != std::string::npos);
    CHECK(plist.find("<key>CFBundleExecutable</key><string>fileEm</string>") != std::string::npos);
    CHECK(cmake.find("OUTPUT_NAME fileEm") != std::string::npos);
    CHECK(fs::exists(fs::path(FILEEM_REPO_ROOT) / "src" / "packaging" / "fileem.icns"));
}

#endif
