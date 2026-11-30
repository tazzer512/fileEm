// The toolkit-free half of the search window (M13): the Folder column, the status texts, the order of the columns.
#include <catch2/catch_test_macros.hpp>
#include <fstream>

#include <string>
#include <vector>

#include "core/natural_order.h"
#include "core/search_results.h"
#include "qt_app.h"
#include "temp_dir.h"
#include "ui/search_window.h"

using namespace fileem;
namespace sr = fileem::search_results;
namespace fs = std::filesystem;
using fileem::testing::TempDir;

TEST_CASE("the Folder column is relative to where the search started", "[search]") {
    const fs::path root = fs::path("/work") / "proj";
    CHECK(sr::folder_of(root, root / "top.jpg") == ".");  // Java: "." for the folder itself, not empty
    CHECK(sr::folder_of(root, root / "a" / "b" / "Deep.JPG") == (fs::path("a") / "b").string());
    CHECK(sr::folder_of(root, root / "Folder" / "photos.jpg") == "Folder");
    CHECK(sr::folder_of(root, fs::path("/elsewhere") / "x.txt") == "/elsewhere");  // outside: shown whole
    CHECK(sr::folder_of(root, fs::path("x.txt")).empty());
}

TEST_CASE("the status texts are Java's", "[search]") {
    CHECK(sr::summary(1, 1) == "1 item found in 1 folder");
    CHECK(sr::summary(3, 2) == "3 items found in 2 folders");
    CHECK(sr::summary(1234, 1000) == "1,234 items found in 1,000 folders");
    CHECK(sr::searching("x") == "Searching\xE2\x80\xA6   x");
    CHECK(sr::stopped("x") == "Stopped.   x");
    CHECK(sr::finished("3 items found in 2 folders", true, 3, 0, 0) == "3 items found in 2 folders");
    CHECK(sr::finished("s", true, 3, 4, 0) == "s (4 s)");
    CHECK(sr::finished("s", true, 3, 0, 2) == "s   \xC2\xB7   2 could not be read");
    CHECK(sr::finished("s", false, sr::kMaxResults, 1, 0) ==
          "Stopped at 50,000 items: use a narrower pattern.   s (1 s)");
    CHECK(sr::finished("s", false, 10, 0, 0) == "s");  // stopped by the user: not the cap's note
    CHECK(sr::removed(3, 2) == "3 items removed   \xC2\xB7   2 left");
    CHECK(sr::removed(1, 0) == "1 item removed   \xC2\xB7   0 left");
    CHECK(sr::failed("/x", "no") == "Cannot search /x: no");
    CHECK(sr::kMaxResults == 50000);
}

TEST_CASE("the columns and their widths", "[search]") {
    CHECK(std::string(sr::title(sr::Column::Name)) == "Name");
    CHECK(std::string(sr::title(sr::Column::Folder)) == "Folder");
    CHECK(std::string(sr::title(sr::Column::Size)) == "Size");
    CHECK(std::string(sr::title(sr::Column::Type)) == "Type");
    CHECK(std::string(sr::title(sr::Column::Modified)) == "Date modified");
    CHECK(sr::default_width(sr::Column::Folder) == 300);
}

TEST_CASE("results sort by each column", "[search]") {
    TempDir tmp;
    const auto make = [&](const std::string& rel, const std::string& content) {
        fs::create_directories((tmp.path() / rel).parent_path());
        std::ofstream(tmp.path() / rel, std::ios::binary) << content;
        return FileEntry::read(tmp.path() / rel);
    };
    const FileEntry file2 = make("a/file2.txt", "xx");
    const FileEntry file10 = make("b/file10.png", "x");
    fs::create_directories(tmp.path() / "dir");
    const FileEntry dir = FileEntry::read(tmp.path() / "dir");
    const fs::path root = tmp.path();
    CHECK(sr::less(sr::Column::Name, root, file2, file10));  // natural: 2 before 10
    CHECK_FALSE(sr::less(sr::Column::Name, root, file10, file2));
    CHECK(sr::less(sr::Column::Folder, root, file2, file10));  // "a" before "b"
    CHECK(sr::less(sr::Column::Folder, root, file2, dir) == (std::string("a") < "."));
    CHECK(sr::less(sr::Column::Size, root, dir, file10));      // a folder has no size: first
    CHECK(sr::less(sr::Column::Size, root, file10, file2));
    CHECK(sr::less(sr::Column::Type, root, dir, file2) == natural_order::less(dir.type(), file2.type()));
}

// CORE-3: sorting 50k results by Folder computed every folder (fs::absolute, allocations) twice per comparison on
// the UI thread. The model keeps each result's folder from when it arrived.
TEST_CASE("sorting results by Folder computes each folder once, not per comparison", "[search][qt]") {
    fileem::testing::qt_app();
    TempDir dir;
    const fs::path root = dir.path();
    ui::SearchResultsModel model(root);
    ui::SearchSortModel sorted;
    sorted.setSourceModel(&model);
    std::vector<FileEntry> batch;
    constexpr int kResults = 300;
    for (int i = 0; i < kResults; ++i) {
        // folders in an order sorting has to change: 299 first, 0 last
        batch.push_back(FileEntry::read(root / ("d" + std::to_string(1000 + kResults - 1 - i)) / "f.txt"));
    }
    const std::uint64_t before_append = sr::folder_of_calls();
    model.append(std::move(batch));
    const std::uint64_t before_sort = sr::folder_of_calls();
    CHECK(before_sort - before_append == kResults);

    sorted.sort(static_cast<int>(sr::Column::Folder), Qt::AscendingOrder);
    CHECK(sr::folder_of_calls() == before_sort);  // the comparisons read the kept folder
    const int folder = static_cast<int>(sr::Column::Folder);
    for (int row = 0; row < kResults; ++row) {
        CHECK(sorted.index(row, folder).data().toString().toStdString() == "d" + std::to_string(1000 + row));
    }
    sorted.sort(folder, Qt::DescendingOrder);
    CHECK(sorted.index(0, folder).data().toString().toStdString() == "d" + std::to_string(1000 + kResults - 1));
    CHECK(sr::folder_of_calls() == before_sort);  // nor does showing it
}
