// Port of AppInfoTest (the About text is M15).
#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <fstream>
#include <regex>
#include <sstream>
#include <string>

#include "core/app_info.h"

namespace {

std::string read_file(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    REQUIRE(in.good());
    std::ostringstream out;
    out << in.rdbuf();
    return out.str();
}

}  // namespace

TEST_CASE("the version is the packaged app version from the pom", "[app_info]") {
    const std::string pom = read_file(std::filesystem::path(FILEEM_REPO_ROOT) / "pom.xml");
    std::smatch m;
    REQUIRE(std::regex_search(pom, m, std::regex("<app.version>([^<]+)</app.version>")));
    CHECK(fileem::app_info::version() == m[1].str());
}

TEST_CASE("the version is the Rust workspace version too", "[app_info]") {
    const std::string cargo = read_file(std::filesystem::path(FILEEM_REPO_ROOT) / "Cargo.toml");
    std::smatch m;
    REQUIRE(std::regex_search(cargo, m, std::regex("\nversion = \"([^\"]+)\"")));
    CHECK(fileem::app_info::version() == m[1].str());
}

TEST_CASE("the build date is yyyy-mm-dd", "[app_info]") {
    const std::string date(fileem::app_info::build_date());
    CHECK(std::regex_match(date, std::regex("\\d{4}-\\d{2}-\\d{2}")));
}

TEST_CASE("the app id names the launcher entry", "[app_info]") {
    CHECK(fileem::app_info::app_id() == "com.fileem.FileEm");
}
