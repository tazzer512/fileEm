// Port of PreviewTest (same test names).
#include <catch2/catch_test_macros.hpp>

#include "core/preview_text.h"
#include "img_support.h"

using namespace fileem;
using namespace fileem::testing;
using preview::Kind;

TEST_CASE("PreviewTest.kindsByName", "[preview]") {
    CHECK(preview::kind_of("", true) == Kind::Folder);
    CHECK(preview::kind_of("png", false) == Kind::Image);
    CHECK(preview::kind_of("jpeg", false) == Kind::Image);
    CHECK(preview::kind_of("psd", false) == Kind::Psd);
    CHECK(preview::kind_of("java", false) == Kind::Text);
    CHECK(preview::kind_of("md", false) == Kind::Text);
    CHECK(preview::is_markdown("md"));  // C++ only: shown rendered
    CHECK(preview::is_markdown("markdown"));
    CHECK(preview::is_markdown("mkdn"));
    CHECK_FALSE(preview::is_markdown("txt"));
    CHECK_FALSE(preview::is_markdown(""));
    CHECK(preview::kind_of("zip", false) == Kind::Other);
    for (const char* video : {"mp4", "mkv", "avi", "mov", "webm", "m4v", "mpg", "wmv"}) {
        INFO(video);
        CHECK(preview::kind_of(video, false) == Kind::Video);  // C++ only: the pane plays them
    }
    CHECK(preview::kind_of("", false) == Kind::Other);
    CHECK(preview::kind_of("cr2", false) == Kind::Raw);
    CHECK(preview::kind_of("jp2", false) == Kind::ImageIo);
    CHECK(preview::kind_of("pdf", false) == Kind::Pdf);  // C++ only: Qt Pdf draws the pages
    CHECK(preview::kind_of("msg", false) == Kind::Mail);  // C++ only: an Outlook message as text
    CHECK(preview::kind_of("docx", false) == Kind::Word);  // C++ only: a Word document as rich text
    CHECK(preview::kind_of("dotm", false) == Kind::Word);
    CHECK(preview::kind_of("doc", false) != Kind::Word);   // the old binary format isn't read
    CHECK(preview::kind_of("3mf", false) == Kind::Model3d);  // C++ only: a shaded view of the model
}

TEST_CASE("PreviewTest.readsTextAndRefusesBinary", "[preview]") {
    TempDir dir;
    const auto text_file = write_bytes(dir.path(), "a.txt", fixtures::text("hello\nw\xc3\xb6rld\n"));
    const auto t = preview::read_text(text_file, 1000);
    REQUIRE(t.has_value());
    CHECK(t->content == "hello\nw\xc3\xb6rld\n");
    CHECK(!t->truncated);

    CHECK(!preview::read_text(write_bytes(dir.path(), "b.bin", {1, 2, 0, 4, 5}), 1000));  // NUL bytes: binary
    CHECK(!preview::read_text(write_bytes(dir.path(), "c.bin", fixtures::Bytes(100, 3)),
                              1000));              // control characters: binary
    CHECK(!preview::read_text(dir.path(), 1000));  // folders are not text
}

TEST_CASE("PreviewTest.longFilesAreCutAtTheLimitWithoutBreakingACharacter", "[preview]") {
    TempDir dir;
    // "e acute" is two bytes in UTF-8; a limit of 5 bytes falls in the middle of the third one
    const auto p = write_bytes(dir.path(), "long.txt", fixtures::text("\xc3\xa9\xc3\xa9\xc3\xa9"));
    const auto t = preview::read_text(p, 5);
    REQUIRE(t.has_value());
    CHECK(t->truncated);
    CHECK(t->content == "\xc3\xa9\xc3\xa9");
}

TEST_CASE("PreviewTest.nonUtf8TextFallsBackToLatin1AndTheBomIsDropped", "[preview]") {
    TempDir dir;
    const auto latin = write_bytes(dir.path(), "latin.txt", {'c', 'a', 'f', 0xe9});
    CHECK(preview::read_text(latin, 100)->content == "caf\xc3\xa9");
    const auto bom = write_bytes(dir.path(), "bom.txt", {0xef, 0xbb, 0xbf, 'h', 'i'});
    CHECK(preview::read_text(bom, 100)->content == "hi");
    CHECK(preview::read_text(write_bytes(dir.path(), "empty.txt", {}), 100).has_value());  // empty is text
}

TEST_CASE("text reading never reads more than the limit and reports a longer file", "[preview]") {
    TempDir dir;
    const auto p = write_bytes(dir.path(), "big.txt", fixtures::Bytes(preview::MAX_TEXT_BYTES + 10, 'a'));
    const auto t = preview::read_text(p, preview::MAX_TEXT_BYTES);
    REQUIRE(t.has_value());
    CHECK(t->content.size() == preview::MAX_TEXT_BYTES);
    CHECK(t->truncated);
    const auto exact = write_bytes(dir.path(), "exact.txt", fixtures::Bytes(100, 'a'));
    CHECK(!preview::read_text(exact, 100)->truncated);
}
