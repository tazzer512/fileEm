// The version, the build date and the About text (M15).
#include "core/app_info.h"

#include <catch2/catch_test_macros.hpp>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <regex>
#include <sstream>
#include <string>

namespace {

std::string read_file(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    REQUIRE(in.good());
    std::ostringstream out;
    out << in.rdbuf();
    return out.str();
}

}  // namespace

TEST_CASE("the version is cpp/VERSION, the one the packages use", "[app_info]") {
    std::string v = read_file(std::filesystem::path(FILEEM_REPO_ROOT) / "cpp" / "VERSION");
    while (!v.empty() && std::isspace(static_cast<unsigned char>(v.back())) != 0) {
        v.pop_back();
    }
    REQUIRE(std::regex_match(v, std::regex("\\d+\\.\\d+\\.\\d+.*")));
    CHECK(fileem::app_info::version() == v);
}

TEST_CASE("the build date is yyyy-mm-dd", "[app_info]") {
    const std::string date(fileem::app_info::build_date());
    CHECK(std::regex_match(date, std::regex("\\d{4}-\\d{2}-\\d{2}")));
}

TEST_CASE("the app id names the launcher entry", "[app_info]") {
    CHECK(fileem::app_info::app_id() == "com.fileem.FileEm");
}
