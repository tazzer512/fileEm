// Tests of the address bar's logic (port of AddressBar; the Rust address.rs tests).
#include "core/address.h"

#include <catch2/catch_test_macros.hpp>

using namespace fileem;
namespace fs = std::filesystem;

namespace {

std::vector<std::string> labels(const std::vector<address::Crumb>& crumbs) {
    std::vector<std::string> out;
    for (const auto& c : crumbs) {
        out.push_back(c.label);
    }
    return out;
}

}  // namespace

#ifndef _WIN32

TEST_CASE("crumbs go from the root down", "[address]") {
    const auto c = address::crumbs("/home/u/2019_09_08");
    CHECK(labels(c) == std::vector<std::string>{"", "home", "u", "2019_09_08"});  // names are shown as they are
    CHECK(c[0].drive);
    CHECK_FALSE(c[1].drive);
    CHECK(c[2].path == fs::path("/home/u"));
    CHECK(address::crumbs("/").size() == 1);
}

TEST_CASE("typed text resolves home, relative paths and dots", "[address]") {
    const fs::path home = "/home/u";
    const std::optional<fs::path> cur = fs::path("/data/x");
    CHECK(address::resolve("~", cur, home) == home);
    CHECK(address::resolve(" ~/docs ", cur, home) == fs::path("/home/u/docs"));
    CHECK(address::resolve("~other", cur, home) == fs::path("/data/x/~other"));  // only "~" and "~/" are home
    CHECK(address::resolve("sub/../y", cur, home) == fs::path("/data/x/y"));
    CHECK(address::resolve("..", cur, home) == fs::path("/data"));
    CHECK(address::resolve("/etc/./hosts", cur, home) == fs::path("/etc/hosts"));
    CHECK(address::resolve("/etc/", cur, home) == fs::path("/etc"));  // no trailing separator
    CHECK_FALSE(address::resolve("   ", cur, home));
}

TEST_CASE("normalize makes a path absolute without dots or a trailing separator", "[address]") {
    CHECK(address::normalize("/a/b/../c/") == fs::path("/a/c"));
    CHECK(address::normalize("/") == fs::path("/"));
}

#else

TEST_CASE("crumbs of a Windows path show the drive as C:", "[address]") {
    const auto c = address::crumbs("C:\\Users\\u");
    CHECK(labels(c) == std::vector<std::string>{"C:", "Users", "u"});
    CHECK(c[0].drive);
}

#endif
