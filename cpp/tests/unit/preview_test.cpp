// What the preview shows for a file.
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
    CHECK(preview::is_markdown("md"));  // shown rendered
    CHECK(preview::is_markdown("markdown"));
    CHECK(preview::is_markdown("mkdn"));
    CHECK_FALSE(preview::is_markdown("txt"));
    CHECK_FALSE(preview::is_markdown(""));
    CHECK(preview::kind_of("zip", false) == Kind::Other);
    for (const char* video : {"mp4", "mkv", "avi", "mov", "webm", "m4v", "mpg", "wmv"}) {
        INFO(video);
        CHECK(preview::kind_of(video, false) == Kind::Video);  // the pane plays them
    }
    for (const char* audio : {"mp3", "flac", "ogg", "oga", "opus", "wav", "m4a", "aac", "aiff", "wma"}) {
        INFO(audio);
        CHECK(preview::kind_of(audio, false) == Kind::Audio);  // the pane plays them, with a visualiser
    }
    for (const char* module : {"mod", "med", "mmd0", "xm", "s3m", "it", "okt", "669", "mptm"}) {
        INFO(module);
        CHECK(preview::kind_of(module, false) == Kind::Module);  // played through libopenmpt
    }
    CHECK(preview::kind_of("sid", false) == Kind::Sid);  // played through libsidplayfp
    CHECK(preview::kind_of("psid", false) == Kind::Sid);
    CHECK(preview::kind_of("mid", false) == Kind::Other);  // the player can't play MIDI
    CHECK(preview::kind_of("midi", false) == Kind::Other);
    CHECK(preview::kind_of("", false) == Kind::Other);
    CHECK(preview::kind_of("cr2", false) == Kind::Raw);
    CHECK(preview::kind_of("jp2", false) == Kind::ImageIo);
    CHECK(preview::kind_of("pdf", false) == Kind::Pdf);  // Qt Pdf draws the pages
    CHECK(preview::kind_of("msg", false) == Kind::Mail);  // an Outlook message as text
    CHECK(preview::kind_of("docx", false) == Kind::Office);  // a Word document as rich text
    CHECK(preview::kind_of("dotm", false) == Kind::Office);
    CHECK(preview::kind_of("doc", false) != Kind::Office);   // the old binary format isn't read
    CHECK(preview::kind_of("3mf", false) == Kind::Model3d);  // a shaded view of the model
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

TEST_CASE("the rest of a long text reads on in pieces that end at a line end, as the start was decoded",
          "[preview][whole-text]") {
    TempDir dir;
    std::string utf8;
    for (int i = 0; utf8.size() < 3000; ++i) {
        utf8 += "r\xC3\xA9gle " + std::to_string(i) + "\r\n";
    }
    const auto p = write_bytes(dir.path(), "u.txt", fixtures::text(utf8));
    const auto first = preview::read_text(p, 1000);
    REQUIRE(first.has_value());
    CHECK(first->truncated);
    CHECK_FALSE(first->latin1);
    CHECK(first->next <= 1000);
    // a "\r\n" is never cut in two: a limit just after the "\r" leaves it to the rest
    const std::size_t cr = utf8.find('\r', 500);
    const auto at_cr = preview::read_text(p, cr + 1);
    REQUIRE(at_cr.has_value());
    CHECK(at_cr->content == utf8.substr(0, cr));
    CHECK(at_cr->next == cr);
    CHECK(preview::read_more(p, at_cr->next, 100, false).content.substr(0, 2) == "\r\n");
    std::string all = first->content;
    std::uint64_t at = first->next;
    int pieces = 0;
    for (;;) {
        const auto piece = preview::read_more(p, at, 700, false);
        ++pieces;
        CHECK_FALSE(piece.lossy);
        all += piece.content;
        if (piece.end) {
            CHECK(piece.next == utf8.size());
            break;
        }
        CHECK(piece.content.back() == '\n');
        CHECK(piece.next > at);
        at = piece.next;
    }
    CHECK(pieces > 2);
    CHECK(all == utf8);

    // Latin-1 stays Latin-1; a piece past the end is empty and the end
    const std::string latin_bytes = "caf\xE9\nna\xEFve\nd\xE9j\xE0\n";
    const auto l = write_bytes(dir.path(), "l.txt", fixtures::text(latin_bytes));
    const auto start = preview::read_text(l, 6);
    REQUIRE(start.has_value());
    CHECK(start->latin1);
    CHECK(start->content == "caf\xC3\xA9\nn");
    const auto rest = preview::read_more(l, start->next, 1000, true);
    CHECK(rest.end);
    CHECK(start->content + rest.content == "caf\xC3\xA9\nna\xC3\xAFve\nd\xC3\xA9j\xC3\xA0\n");
    CHECK(preview::read_more(l, latin_bytes.size() + 5, 100, true).content.empty());
    CHECK(preview::read_more(l, latin_bytes.size() + 5, 100, true).end);

    // one long line: cut between characters, never inside one; bytes that aren't UTF-8 later on become U+FFFD
    const auto line = write_bytes(dir.path(), "line.txt", fixtures::text("\xC3\xA9\xC3\xA9\xC3\xA9\xC3\xA9\xFF!"));
    const auto a = preview::read_more(line, 0, 5, false);
    CHECK(a.content == "\xC3\xA9\xC3\xA9");
    CHECK(a.next == 4);
    const auto b = preview::read_more(line, a.next, 100, false);
    CHECK(b.content == "\xC3\xA9\xC3\xA9\xEF\xBF\xBD!");
    CHECK(b.lossy);
    CHECK(b.end);
}

// ---- asked for 2026-12-22: classes, models, ASP.NET pages, "Show as" ----

TEST_CASE("PreviewTest.classesModelsAndAspNetPagesByName", "[preview]") {
    CHECK(preview::kind_of("class", false) == Kind::JavaClass);
    CHECK(preview::kind_of("stl", false) == Kind::Model3d);
    CHECK(preview::kind_of("obj", false) == Kind::Model3d);
    for (const char* page : {"aspx", "ascx", "asax", "ashx", "asmx", "master", "cshtml"}) {
        INFO(page);
        CHECK(preview::kind_of(page, false) == Kind::Text);
    }
}

// Visual Studio saves pages as UTF-16: every other byte is 0, and the file counted as binary.
TEST_CASE("PreviewTest.utf16IsText", "[preview]") {
    const std::string page = "<%@ Page Language=\"C#\" %>\r\n<p>caf\xc3\xa9</p>\r\n";
    std::string little, big;  // "é" is one unit, everything else ASCII
    for (std::size_t i = 0; i < page.size(); ++i) {
        const char low = page[i] == '\xc3' ? '\xe9' : page[i];
        i += page[i] == '\xc3' ? 1 : 0;
        little += {low, '\0'};
        big += {'\0', low};
    }
    TempDir dir;
    for (const auto& [name, content] : std::vector<std::pair<std::string, std::string>>{
             {"le-bom.aspx", "\xff\xfe" + little}, {"be-bom.aspx", "\xfe\xff" + big}, {"le.aspx", little}, {"be.aspx", big}}) {
        INFO(name);
        const auto t = preview::read_text(write_bytes(dir.path(), name, fixtures::text(content)), 10000);
        REQUIRE(t);
        CHECK(t->content == page);
        CHECK(t->utf16);
        CHECK_FALSE(t->binary);
    }
}

TEST_CASE("PreviewTest.binaryShowsAsTextOnlyWhenAskedFor", "[preview]") {
    const fixtures::Bytes data{'M', 'Z', 0, 1, 'h', 'i', '\n', 0xff};
    CHECK_FALSE(preview::text_of(data, false));
    const auto t = preview::text_of(data, false, true);
    REQUIRE(t);
    CHECK(t->binary);
    CHECK(t->content.find('\0') == std::string::npos);
    CHECK(t->content.starts_with("MZ"));
    CHECK(t->content.find("hi\n") != std::string::npos);
    // plain text stays what it is, asked for or not
    const auto plain = preview::text_of(fixtures::text("abc"), false, true);
    REQUIRE(plain);
    CHECK_FALSE(plain->binary);
    CHECK(plain->content == "abc");
}

TEST_CASE("PreviewTest.rawBytesInRowsOfSixteen", "[preview]") {
    CHECK(preview::hex_dump({}).empty());
    fixtures::Bytes data;
    for (int i = 0; i < 18; ++i) {
        data.push_back(static_cast<std::uint8_t>('0' + i));
    }
    data[1] = 0;
    CHECK(preview::hex_dump(data) ==
          "00000000  30 00 32 33 34 35 36 37  38 39 3a 3b 3c 3d 3e 3f  0.23456789:;<=>?\n"
          "00000010  40 41" + std::string(45, ' ') + "@A\n");
    TempDir dir;
    const auto file = write_bytes(dir.path(), "a.bin", data);
    const auto whole = preview::read_raw(file);
    REQUIRE(whole);
    CHECK_FALSE(whole->truncated);
    CHECK(whole->content == preview::hex_dump(data));
    const auto start = preview::read_raw(file, 16);
    REQUIRE(start);
    CHECK(start->truncated);
    CHECK(start->content == preview::hex_dump(std::span(data).first(16)));
    CHECK_FALSE(preview::read_raw(dir.path()));
}

TEST_CASE("PreviewTest.aFileShownAsSomethingElseTakesThatNamesColoursAndChecks", "[preview]") {
    using preview::ViewAs;
    CHECK(preview::assumed_name(ViewAs::Auto, "a.conf") == "a.conf");
    CHECK(preview::assumed_name(ViewAs::Json, "a.conf") == "x.json");
    CHECK(preview::assumed_name(ViewAs::Text, "a.json").find('.') == std::string::npos);
    CHECK(std::string(preview::view_name(ViewAs::Raw)) == "Raw (hexadecimal)");
}
