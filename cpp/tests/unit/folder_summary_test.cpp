// What the preview says about a folder (core/folder_summary).
#include <catch2/catch_test_macros.hpp>
#include <filesystem>
#include <fstream>
#include <stop_token>
#include <string>

#include "core/folder_summary.h"
#include "temp_dir.h"

using namespace fileem;
using fileem::testing::TempDir;
namespace fs = std::filesystem;

namespace {

void file(const fs::path& p, std::size_t bytes) {
    fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary) << std::string(bytes, 'x');
}

}  // namespace

TEST_CASE("a folder's files are counted with those in its folders, the largest named", "[folder-summary]") {
    TempDir tmp;
    const fs::path dir = tmp.path() / "d";
    file(dir / "a.txt", 100);
    file(dir / "sub" / "big.bin", 5000);
    file(dir / "sub" / "deep" / "c.bin", 3000);
    fs::create_directories(dir / "empty");
    file(tmp.path() / "outside.bin", 100'000);
    fs::create_symlink(tmp.path() / "outside.bin", dir / "link.bin");
    fs::create_directory_symlink(tmp.path(), dir / "up");  // round and round when followed
    const auto s = folder_summary::summarise(dir, {});
    CHECK(s.direct_folders == 2);
    CHECK(s.direct_files == 3);  // a link is a file
    CHECK(s.all == Totals{8100, 5, 3});
    REQUIRE(s.largest.size() == 3);
    CHECK(s.largest[0] == folder_summary::LargeFile{fs::path("sub") / "big.bin", 5000});
    CHECK(s.largest[2].bytes == 100);
    CHECK_FALSE(s.cut);
    const std::string text = folder_summary::to_text("d", s);
    CHECK(text.starts_with("d\nFolder\n\n2 folders and 3 files\nWith everything in its folders: 5 files · 7.91 KB"));
    CHECK(text.find("Largest files\nsub/big.bin   4.88 KB\nsub/deep/c.bin") != std::string::npos);
}

TEST_CASE("a folder summary keeps the largest few, stops at its limits and when asked", "[folder-summary]") {
    TempDir tmp;
    const fs::path dir = tmp.path() / "d";
    for (std::size_t i = 1; i <= 30; ++i) {
        file(dir / ("f" + std::to_string(i)), i);
    }
    auto s = folder_summary::summarise(dir, {});
    REQUIRE(s.largest.size() == folder_summary::LARGEST);
    CHECK(s.largest.front().bytes == 30);
    CHECK(s.largest.back().bytes == 30 - folder_summary::LARGEST + 1);
    CHECK(folder_summary::to_text("d", s).find("30 files · ") != std::string::npos);
    s = folder_summary::summarise(dir, {}, nullptr, {.items = 10});
    CHECK(s.cut);
    CHECK(s.all.files == 10);
    CHECK(folder_summary::to_text("d", s).find("More than 10 files") != std::string::npos);
    std::stop_source stop;
    stop.request_stop();
    CHECK(folder_summary::summarise(dir, stop.get_token()).all.files == 0);
    CHECK_THROWS(folder_summary::summarise(tmp.path() / "gone", {}));
    fs::create_directories(tmp.path() / "e");
    CHECK(folder_summary::to_text("e", folder_summary::summarise(tmp.path() / "e", {})) == "e\nFolder\n\nEmpty");
    folder_summary::Summary odd;
    odd.all = {5, 2, 0};
    odd.direct_files = 2;
    odd.largest = {{std::string(100, 'n') + "\n.txt", 5}};
    const std::string text = folder_summary::to_text("o", odd);
    CHECK(text.find("nnn…nnn") != std::string::npos);
    CHECK(text.find("nn .txt   5 bytes") != std::string::npos);  // a line break in a name is no line of its own
}
