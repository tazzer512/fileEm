// File types and categories.
#include "core/file_types.h"

#include <catch2/catch_test_macros.hpp>

using namespace fileem::file_types;

TEST_CASE("extensionIsLowercasedAndIgnoresLeadingAndTrailingDots", "[file_types]") {
    CHECK(extension("Photo.JPG", false) == "jpg");
    CHECK(extension("a.tar.gz", false) == "gz");
    CHECK(extension(".bashrc", false) == "");
    CHECK(extension("trailing.", false) == "");
    CHECK(extension("noext", false) == "");
    CHECK(extension("dir.with.dots", true) == "");
}

TEST_CASE("categoriesAndDescriptions", "[file_types]") {
    CHECK(category("", true) == Category::Folder);
    CHECK(category("png", false) == Category::Image);
    CHECK(category("java", false) == Category::Code);
    CHECK(category("unknownext", false) == Category::File);
    CHECK(description("", Category::Folder) == "Folder");
    CHECK(description("", Category::File) == "File");
    CHECK(description("xyz", Category::File) == "XYZ File");
    CHECK(description("png", Category::Image) == "PNG Image");
}
