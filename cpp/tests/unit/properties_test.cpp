// The java.util.Properties reader and writer (the behaviour the Java Session relies on).
#include "core/properties.h"

#include <catch2/catch_test_macros.hpp>
#include <string>

using namespace fileem::properties;

namespace {
Entries read(const std::string& text) {
    const auto parsed = parse(text);
    REQUIRE(parsed.ok());
    return parsed.entries;
}
}  // namespace

TEST_CASE("separators: =, : and whitespace, with whitespace around them", "[properties]") {
    const auto e = read("a=1\nb:2\nc 3\nd = 4\ne\t:\t5\nf=\ng\nh == 6\n");
    CHECK(e.at("a") == "1");
    CHECK(e.at("b") == "2");
    CHECK(e.at("c") == "3");
    CHECK(e.at("d") == "4");
    CHECK(e.at("e") == "5");
    CHECK(e.at("f") == "");
    CHECK(e.at("g") == "");
    CHECK(e.at("h") == "= 6");  // only the first separator counts
}

TEST_CASE("comments and blank lines are skipped, a comment is not continued", "[properties]") {
    const auto e = read("# a comment \\\nx=1\n  ! another\n\n   \ny=2\n");
    CHECK(e.size() == 2);
    CHECK(e.at("x") == "1");
    CHECK(e.at("y") == "2");
}

TEST_CASE("line continuations drop the leading whitespace of the next line", "[properties]") {
    const auto e = read("k=one \\\n    two\\\n\tthree\nlast=a\\\\\nnext=b\n");
    CHECK(e.at("k") ==
          "one two"
          "three");
    CHECK(e.at("last") == "a\\");  // an even number of backslashes does not continue
    CHECK(e.at("next") == "b");
}

TEST_CASE("CRLF and CR line ends", "[properties]") {
    const auto e = read("a=1\r\nb=2\rc=3\r\n\r\nd=4\\\r\n  5\r\n");
    CHECK(e.at("a") == "1");
    CHECK(e.at("b") == "2");
    CHECK(e.at("c") == "3");
    CHECK(e.at("d") == "45");
}

TEST_CASE("escapes in keys and values", "[properties]") {
    const auto e = read("a\\ b\\=c\\:d=x\\ty\\nz\\\\w\\#\\!\\q\n");
    REQUIRE(e.count("a b=c:d") == 1);
    CHECK(e.at("a b=c:d") == "x\ty\nz\\w#!q");
}

TEST_CASE("\\uXXXX escapes, surrogate pairs become one character", "[properties]") {
    const auto e = read("a=\\u00fc\\u00FC\nb=\\uD83D\\uDE00\nc=\\u65E5\\u672c\n");
    CHECK(e.at("a") == "\xC3\xBC\xC3\xBC");
    CHECK(e.at("b") == "\xF0\x9F\x98\x80");
    CHECK(e.at("c") == "\xE6\x97\xA5\xE6\x9C\xAC");
}

TEST_CASE("a lone surrogate becomes '?' like Java's encoder", "[properties]") {
    CHECK(read("a=x\\uD83Dy\n").at("a") == "x?y");
    CHECK(read("a=\\uDE00\n").at("a") == "?");
}

TEST_CASE("raw UTF-8 is read as it is", "[properties]") {
    CHECK(read("k=\xC3\xBC\xF0\x9F\x98\x80\n").at("k") == "\xC3\xBC\xF0\x9F\x98\x80");
}

TEST_CASE("malformed input stops the reading and keeps the lines before", "[properties]") {
    const auto bad_escape = parse("good=1\nk=\\uZZ\nlater=2\n");
    CHECK_FALSE(bad_escape.ok());
    CHECK(bad_escape.entries.size() == 1);
    CHECK(bad_escape.entries.at("good") == "1");

    CHECK_FALSE(parse("k=\\u12").ok());  // too short

    const auto bad_utf8 = parse(std::string("a=1\nb=2\nc=\xFF\xFE\nd=4\n"));
    CHECK_FALSE(bad_utf8.ok());
    CHECK(bad_utf8.entries.size() == 2);
    CHECK_FALSE(parse(std::string("k=\xC3")).ok());  // truncated sequence
}

TEST_CASE("the last line needs no line end; a trailing backslash is dropped", "[properties]") {
    CHECK(read("a=1").at("a") == "1");
    CHECK(read("a=1\\").at("a") == "1");
    CHECK(read("").empty());
}

TEST_CASE("store escapes like Properties.store and sorts the keys", "[properties]") {
    Entries e{{"b key", " lead=x:y#z!\\\t\n"}, {"a", "plain"}};
    const std::string text = store(e, "fileEm session", false, "Mon Nov 16 10:00:00 UTC 2026");
    CHECK(text ==
          "#fileEm session\n#Mon Nov 16 10:00:00 UTC 2026\n"
          "a=plain\n"
          "b\\ key=\\ lead\\=x\\:y\\#z\\!\\\\\\t\\n\n");
    CHECK(read(text) == e);
}

TEST_CASE("store writes raw UTF-8 or pure ASCII with \\u escapes", "[properties]") {
    Entries e{{"k\xC3\xBC", "\xC3\xBC\xF0\x9F\x98\x80\x01"}};
    const std::string raw = store(e, "", false, "D");
    CHECK(raw == "#D\nk\xC3\xBC=\xC3\xBC\xF0\x9F\x98\x80\x01\n");
    const std::string ascii = store(e, "", true, "D");
    CHECK(ascii == "#D\nk\\u00FC=\\u00FC\\uD83D\\uDE00\\u0001\n");
    CHECK(read(ascii) == e);
    CHECK(read(raw) == e);
    for (const char c : ascii) {
        CHECK(static_cast<unsigned char>(c) < 0x80);
    }
}

TEST_CASE("bytes that are not UTF-8 are written as U+FFFD, keeping the file readable", "[properties]") {
    Entries e{{"k", std::string("a\xFF"
                                "b")}};
    const std::string text = store(e, "", false, "D");
    CHECK(parse(text).ok());
    CHECK(read(text).at("k") ==
          "a\xEF\xBF\xBD"
          "b");
}

TEST_CASE("the date line looks like Date.toString()", "[properties]") {
    const std::string date = java_date_now();
    // "Mon Nov 16 10:11:12 UTC 2026"
    CHECK(date.size() == 28);
    CHECK(date.substr(20, 4) == "UTC ");
}
