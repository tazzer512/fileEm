// Port of fileem-core's fs::measure tests (the Properties window's background walk).
#include "core/measure.h"

#include <catch2/catch_test_macros.hpp>
#include <filesystem>
#include <stop_token>

#include "temp_dir.h"

using namespace fileem;
using fileem::testing::TempDir;
namespace fs = std::filesystem;

namespace {
void write_file(const fs::path& p, const std::string& content) {
    fs::create_directories(p.parent_path());
    fileem::testing::write_file(p, content);
}
}  // namespace

TEST_CASE("measure counts files, folders and bytes", "[measure]") {
    TempDir tmp;
    const fs::path d = tmp.path() / "top";
    write_file(d / "one.txt", "12345");
    write_file(d / "a/two.txt", "123");
    write_file(d / "a/b/three.bin", std::string(100, 'x'));
    CHECK(measure::totals({d}, {}) == Totals{108, 3, 2});                       // the folder itself isn't counted
    CHECK(measure::totals({d / "a", d / "one.txt"}, {}) == Totals{108, 3, 2});  // with several paths each folder counts
}

#ifndef _WIN32
TEST_CASE("measure does not follow links", "[measure]") {
    TempDir tmp;
    const fs::path d = tmp.path() / "top";
    write_file(tmp.path() / "outside/big", std::string(1000, 'x'));
    fs::create_directories(d);
    fs::create_directory_symlink(tmp.path() / "outside", d / "link");
    CHECK(measure::totals({d}, {}) == Totals{0, 1, 0});  // the link counts as an item, its target doesn't
}
#endif

TEST_CASE("measure stops when asked and skips missing paths", "[measure]") {
    TempDir tmp;
    write_file(tmp.path() / "f", "x");
    std::stop_source stop;
    stop.request_stop();
    CHECK(measure::totals({tmp.path()}, stop.get_token()) == Totals{});
    CHECK(measure::totals({tmp.path() / "gone"}, {}) == Totals{});
}
