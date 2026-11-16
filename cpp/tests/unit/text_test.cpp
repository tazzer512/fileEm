// Tests of the UTF-8 and case helpers (no Java counterpart: Java strings are UTF-16).
#include "core/text.h"

#include <catch2/catch_test_macros.hpp>
#include <string>

using namespace fileem;

TEST_CASE("decoding keeps undecodable bytes apart and round trips", "[text]") {
    const std::string valid = "a\xC3\xA9\xE2\x82\xAC\xF0\x9F\x98\x80";
    CHECK(text::decode(valid).size() == 4);
    CHECK(text::encode(text::decode(valid)) == valid);
    const std::string broken = "a\xFF\xC3(\xE2\x82";
    const auto cps = text::decode(broken);
    CHECK(text::encode(cps) == broken);
    CHECK(cps[1] == text::kRawByteBase + 0xFF);
    // overlong and surrogate encodings are not valid
    CHECK(text::decode("\xC0\x80").size() == 2);
    CHECK(text::decode("\xED\xA0\x80").size() == 3);
}

TEST_CASE("case mapping covers Latin, Greek and Cyrillic", "[text]") {
    CHECK(text::to_lower("ABC \xC3\x89\xC3\x96 \xCE\x91\xCE\xA9 \xD0\x96") ==
          "abc \xC3\xA9\xC3\xB6 \xCE\xB1\xCF\x89 \xD0\xB6");
    CHECK(text::to_upper("png \xC3\xA9") == "PNG \xC3\x89");
    CHECK(text::fold(0x3C2) == text::fold(0x3C3));  // final sigma
    CHECK(text::fold(0xD7) == 0xD7);                // the multiplication sign has no case
}

TEST_CASE("whitespace helpers follow Java", "[text]") {
    CHECK(text::is_blank(""));
    CHECK(text::is_blank(" \t\n"));
    CHECK_FALSE(text::is_blank(" a "));
    CHECK(text::strip("  a b \t") == "a b");
    CHECK(text::trim("\x01 a \x02") == "a");
}
