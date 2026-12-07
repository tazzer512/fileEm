// The preview's checks and formatters for JSON, XML, YAML and .properties (core/text_check, C++ only, asked for
// 2026-12-07): the first problem's line and column, formatting with the file's own indentation, and formatting that
// never changes what a file means.
#include "core/text_check.h"

#include <catch2/catch_test_macros.hpp>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

using namespace fileem::text_check;

namespace {

/// "line:column message" of the first problem, or "" when valid.
std::string problem(Kind kind, std::string_view text) {
    const auto p = check(kind, text);
    return p ? std::to_string(p->line) + ":" + std::to_string(p->column) + " " + p->message : "";
}

std::string formatted(Kind kind, std::string_view text) {
    const Formatted f = format(kind, text);
    INFO((f.problem ? f.problem->message : std::string()));
    REQUIRE(f.ok());
    return *f.text;
}

std::string refusal(Kind kind, std::string_view text) {
    const Formatted f = format(kind, text);
    REQUIRE_FALSE(f.ok());
    REQUIRE(f.problem);
    return f.problem->message;
}

}  // namespace

TEST_CASE("files are checked by their extension", "[text_check]") {
    CHECK(kind_for("package.json") == Kind::Json);
    CHECK(kind_for("pom.xml") == Kind::Xml);
    CHECK(kind_for("App.CSPROJ") == Kind::Xml);
    CHECK(kind_for("ci.yml") == Kind::Yaml);
    CHECK(kind_for("compose.yaml") == Kind::Yaml);
    CHECK(kind_for("app.properties") == Kind::Properties);
    CHECK_FALSE(kind_for("notes.txt"));
    CHECK_FALSE(kind_for("json"));
    CHECK(std::string(name(Kind::Json)) == "JSON");
}

TEST_CASE("JSON: strict, with the first problem's line and column", "[text_check][json]") {
    CHECK(problem(Kind::Json, "{\"a\": [1, 2.5e-3, true, null, \"x\\u00e9\"], \"b\": {}}\n").empty());
    CHECK(problem(Kind::Json, "\xEF\xBB\xBF[1]").empty());  // a byte order mark is fine
    CHECK(problem(Kind::Json, "\"just a string\"").empty());
    CHECK(problem(Kind::Json, "{\n  \"a\": 1,\n}") == "2:9 A comma before '}' is not allowed");
    CHECK(problem(Kind::Json, "[1,\n 2,]") == "2:3 A comma before ']' is not allowed");
    CHECK(problem(Kind::Json, "{\"a\": 1 \"b\": 2}") == "1:9 Expected ',' or '}'");
    CHECK(problem(Kind::Json, "{a: 1}") == "1:2 Expected a key in double quotes or '}'");
    CHECK(problem(Kind::Json, "{\"a\" 1}") == "1:6 Expected ':' after the key");
    CHECK(problem(Kind::Json, "[01]") == "1:2 A number can't start with 0");
    CHECK(problem(Kind::Json, "[1.]") == "1:2 Invalid number: a digit must follow the '.'");
    CHECK(problem(Kind::Json, "[True]") ==
          "1:2 Unknown word 'True' (strings need double quotes; the words are true, false and null)");
    CHECK(problem(Kind::Json, "[\"a\nb\"]") == "1:4 The string is not closed on its line (a '\"' is missing)");
    CHECK(problem(Kind::Json, "[\"\\x\"]") == "1:3 Unknown escape \\x (only \\\" \\\\ \\/ \\b \\f \\n \\r \\t \\u)");
    CHECK(problem(Kind::Json, "{\"a\": [1,\n2") == "2:2 The text ends before the '[' on line 1 is closed");
    CHECK(problem(Kind::Json, "{} {}") == "1:4 Unexpected '{' after the end of the JSON value");
    CHECK(problem(Kind::Json, "  \n") == "2:1 The file holds no JSON value");
    CHECK(problem(Kind::Json, "[\"é\", ?]") == "1:7 Expected a value, found '?'");  // columns count characters
    CHECK(problem(Kind::Json, "[\"\xff\"]") == "1:3 This isn't valid UTF-8 text");
}

TEST_CASE("JSON: formatted one value per line, in the file's own indentation", "[text_check][json]") {
    CHECK(formatted(Kind::Json, "{\"a\":[1,2],\"b\":{},\"c\":[],\"d\":{\"e\":null}}\n") ==
          "{\n"
          "  \"a\": [\n"
          "    1,\n"
          "    2\n"
          "  ],\n"
          "  \"b\": {},\n"
          "  \"c\": [],\n"
          "  \"d\": {\n"
          "    \"e\": null\n"
          "  }\n"
          "}\n");
    // four spaces in the file: four spaces formatted; strings and numbers exactly as they were; no final line end kept
    CHECK(formatted(Kind::Json, "{\n    \"a\":  \"x : , {\",\n        \"b\" : 1.50E+3}") ==
          "{\n    \"a\": \"x : , {\",\n    \"b\": 1.50E+3\n}");
    CHECK(formatted(Kind::Json, "[\n\t1,\n\t[2]\n]\n") == "[\n\t1,\n\t[\n\t\t2\n\t]\n]\n");  // tabs
    CHECK(formatted(Kind::Json, "\xEF\xBB\xBF[1]\r\n") == "\xEF\xBB\xBF[\n  1\n]\n");
    CHECK(refusal(Kind::Json, "[1,]") == "A comma before ']' is not allowed");
    // deep nesting needs no stack to check; formatting stops where the indentation alone would be huge
    const std::string deep = std::string(100000, '[') + std::string(100000, ']');
    CHECK(problem(Kind::Json, deep).empty());
    CHECK(refusal(Kind::Json, deep) == "Nested more than 500 levels deep: too deep to format");
    CHECK(format(Kind::Json, std::string(kMaxFormatDepth, '[') + "1" + std::string(kMaxFormatDepth, ']')).ok());
}

TEST_CASE("XML: well-formed, with the first problem's line and column", "[text_check][xml]") {
    CHECK(problem(Kind::Xml,
                  "<?xml version=\"1.0\"?>\n<!-- c -->\n<!DOCTYPE a>\n<a x='1' y=\"&amp;&#65;&#x42;\">t<![CDATA[<>]]>"
                  "<b/><?pi data?></a>\n")
              .empty());
    CHECK(problem(Kind::Xml, "<a>\n  <b>\n</a>") == "3:1 Expected </b> (opened on line 2) but found </a>");
    CHECK(problem(Kind::Xml, "<a>\n<b></b>") == "1:1 The element <a> is not closed");
    CHECK(problem(Kind::Xml, "<a x='1' x='2'/>") == "1:10 The attribute x is given twice");
    CHECK(problem(Kind::Xml, "<a x=1/>") == "1:6 The value of x must be in quotes");
    CHECK(problem(Kind::Xml, "<a x='1'y='2'/>") == "1:9 Expected a space before the attribute");
    CHECK(problem(Kind::Xml, "<a>&nbsp;</a>") == "1:4 Unknown entity &nbsp;");
    CHECK(problem(Kind::Xml, "<!DOCTYPE a [<!ENTITY nbsp \"&#160;\">]><a>&nbsp;</a>").empty());  // declared there
    // a quote in a comment or instruction of the DOCTYPE's internal subset is text (DocBook's target databases)
    CHECK(problem(Kind::Xml, "<!DOCTYPE a [\n<!-- each 'id' attribute -->\n<?pi it's?>\n]>\n<a/>").empty());
    CHECK(problem(Kind::Xml, "<!DOCTYPE a [<!-- open ]><a/>") == "1:14 The comment is not closed with '-->'");
    const std::string doc = "<!DOCTYPE a [\n<!-- 'x -->\n]>\n<a><b/></a>\n";
    CHECK(format(Kind::Xml, doc).text == "<!DOCTYPE a [\n<!-- 'x -->\n]>\n<a>\n  <b/>\n</a>\n");
    CHECK(problem(Kind::Xml, "<a>A & B</a>") == "1:6 '&' must start a reference like &amp; (write a lone & as &amp;)");
    CHECK(problem(Kind::Xml, "<a/><b/>") == "1:5 Only one root element is allowed");
    CHECK(problem(Kind::Xml, "<a/>x") == "1:5 Text after the root element");
    CHECK(problem(Kind::Xml, "<a><!-- a -- b --></a>") == "1:11 '--' is not allowed inside a comment");
    CHECK(problem(Kind::Xml, "\n<?xml version='1.0'?><a/>") ==
          "2:1 The XML declaration (<?xml ...?>) may only come first in the file");
    CHECK(problem(Kind::Xml, "<a>1 < 2</a>") == "1:6 '<' must start a tag (write a lone < as &lt;)");
    CHECK(problem(Kind::Xml, "<a>\x01</a>") == "1:4 The character U+0001 is not allowed in XML");
    CHECK(problem(Kind::Xml, "<!-- only -->") == "1:14 The file has no root element");
    CHECK(problem(Kind::Xml, "</a>") == "1:1 The end tag </a> closes no open element");
}

TEST_CASE("XML: elements of elements re-indented, text and its markup kept exactly", "[text_check][xml]") {
    CHECK(formatted(Kind::Xml,
                    "<?xml version=\"1.0\"?>\n"
                    "<project>\n"
                    "<!-- the parts -->\n"
                    "<parts><part id=\"1\">  Wheel  <b>big</b>\n tail</part>"
                    "<part id='2'/><empty>   </empty>\n"
                    "<pre xml:space=\"preserve\"><x/>  <y/></pre>"
                    "</parts></project>\n") ==
          "<?xml version=\"1.0\"?>\n"
          "<project>\n"
          "  <!-- the parts -->\n"
          "  <parts>\n"
          "    <part id=\"1\">  Wheel  <b>big</b>\n tail</part>\n"
          "    <part id='2'/>\n"
          "    <empty></empty>\n"
          "    <pre xml:space=\"preserve\"><x/>  <y/></pre>\n"
          "  </parts>\n"
          "</project>\n");
    // the file's own step (4 here) and CDATA kept
    CHECK(formatted(Kind::Xml, "<a>\n    <b>\n        <c><![CDATA[ x ]]></c></b></a>") ==
          "<a>\n    <b>\n        <c><![CDATA[ x ]]></c>\n    </b>\n</a>");
    CHECK(refusal(Kind::Xml, "<a><b></a>") == "Expected </b> (opened on line 1) but found </a>");
    const auto nested = [](std::size_t n) {
        std::string x;
        for (std::size_t i = 0; i < n; ++i) {
            x += "<a>";
        }
        x += "<b/>";
        for (std::size_t i = 0; i < n; ++i) {
            x += "</a>";
        }
        return x;
    };
    CHECK(problem(Kind::Xml, nested(50000)).empty());
    CHECK(refusal(Kind::Xml, nested(50000)) == "Nested more than 500 levels deep: too deep to format");
    CHECK(format(Kind::Xml, nested(kMaxFormatDepth - 1)).ok());
    // many text nodes: checked in linear time (each search stays inside its own text)
    std::string many = "<r>";
    for (int i = 0; i < 200000; ++i) {
        many += "<i>t</i>";
    }
    many += "</r>";
    CHECK(problem(Kind::Xml, many).empty());
}

TEST_CASE("YAML: checked by yaml-cpp, too deep nesting refused before", "[text_check][yaml]") {
    CHECK(problem(Kind::Yaml, "a: 1\nb:\n  - x\n  - {c: d}\n---\nsecond: doc\n").empty());
    // a quote left open to the end, which yaml-cpp lets pass, is found where it opens
    CHECK(problem(Kind::Yaml, "a: \"open\nb: 2\n") == "1:4 The double-quoted string is not closed");
    CHECK(problem(Kind::Yaml, "x:\n  - 'it\n") == "2:5 The single-quoted string is not closed");
    // quotes that open nothing: in plain text, in block scalars, closed over lines
    CHECK(problem(Kind::Yaml, "a: it's fine\nb: x 'y\nc: |\n  \"not a string\nd: \"two\n  lines\"\n").empty());
    CHECK(problem(Kind::Yaml, "a: 1\n b: 2\n").starts_with("2:"));
    const std::string open_bracket = problem(Kind::Yaml, "key: [1, 2\nother: 3\n");
    CHECK_FALSE(open_bracket.empty());
    // yaml-cpp 0.8.0 reads empty documents forever at a lone ',' (found by fuzz_text_check): stopped, with its place
    CHECK(problem(Kind::Yaml, ",") == "1:1 Unexpected ','");
    CHECK(problem(Kind::Yaml, "a: 1\n,\n").starts_with("2:1 "));
    CHECK_FALSE(format(Kind::Yaml, ",").ok());
    // control characters aren't YAML (a NUL ended yaml-cpp's reading early; found by fuzz_text_check)
    CHECK(problem(Kind::Yaml, std::string("\0\n ", 3)) == "1:1 The character U+0000 is not allowed in YAML");
    CHECK(problem(Kind::Yaml, "a: b\x7f\n") == "1:5 The character U+007F is not allowed in YAML");
    std::string deep;
    for (std::size_t i = 0; i < kMaxYamlDepth + 5; ++i) {
        deep += std::string(i * 2, ' ') + "k:\n";
    }
    CHECK(problem(Kind::Yaml, deep).find("levels deep: not checked") != std::string::npos);
    CHECK(problem(Kind::Yaml, std::string(5000, '[') + std::string(5000, ']'))
              .find("levels deep: not checked") != std::string::npos);
}

TEST_CASE("YAML: re-indented by the file's step, comments and scalars kept", "[text_check][yaml]") {
    // mostly two spaces: the block at four comes in line; comments follow their lines
    CHECK(formatted(Kind::Yaml,
                    "# settings\n"
                    "name:    app   \n"
                    "server:\n"
                    "  port: 8080 # the port\n"
                    "  hosts:\n"
                    "  -   a.example\n"
                    "  - b.example\n"
                    "db:\n"
                    "    user: admin\n"
                    "    # who\n"
                    "    pass: \"x: y\"\n") ==
          "# settings\n"
          "name: app\n"
          "server:\n"
          "  port: 8080 # the port\n"
          "  hosts:\n"
          "  - a.example\n"
          "  - b.example\n"
          "db:\n"
          "  user: admin\n"
          "  # who\n"
          "  pass: \"x: y\"\n");
    // block scalars move with their key and keep their own lines (trailing spaces in them too)
    CHECK(formatted(Kind::Yaml,
                    "a:\n"
                    "  b: 1\n"
                    "c:\n"
                    "    script: |\n"
                    "        echo one  \n"
                    "\n"
                    "          indented\n"
                    "    next: >-\n"
                    "        folded\n") ==
          "a:\n"
          "  b: 1\n"
          "c:\n"
          "  script: |\n"
          "      echo one  \n"
          "\n"
          "        indented\n"
          "  next: >-\n"
          "      folded\n");
    // sequences of mappings, flow collections over lines, plain scalars over lines, anchors and aliases
    CHECK(formatted(Kind::Yaml,
                    "items:\n"
                    "    - name: one\n"
                    "      tags: [a,\n"
                    "         b]\n"
                    "    - name: two\n"
                    "      text: long\n"
                    "        words\n"
                    "base: &b\n"
                    "    x: 1\n"
                    "copy: *b\n") ==
          "items:\n"
          "    - name: one\n"
          "      tags: [a,\n"
          "         b]\n"
          "    - name: two\n"
          "      text: long\n"
          "        words\n"
          "base: &b\n"
          "    x: 1\n"
          "copy: *b\n");
    CHECK(formatted(Kind::Yaml, "a: 1\r\nb:\r\n      c: 2") == "a: 1\nb:\n  c: 2");
    CHECK(refusal(Kind::Yaml, "? [a, b]\n: c\n") == "Formatting doesn't handle complex keys ('? '); nothing was changed.");
    CHECK(refusal(Kind::Yaml, "a: 1\n b: 2\n").size() > 0);  // invalid: its problem
}

TEST_CASE("properties: malformed escapes and keys given twice", "[text_check][properties]") {
    CHECK(problem(Kind::Properties, "# c\na=1\nb = two \\\n    lines\nc\\u00e9=3\n").empty());
    CHECK(problem(Kind::Properties, "a=1\nb=\\u12x4\n") == "2:3 Malformed \\uXXXX escape");
    CHECK(problem(Kind::Properties, "a=1\n\nb=2\na = 3\n") ==
          "4:1 The key \"a\" is given twice (first on line 1); the later value wins");
    CHECK(problem(Kind::Properties, "a=\xff\n") == "1:3 This isn't valid UTF-8 text");
}

TEST_CASE("properties: key = value, continuations indented, order and comments kept", "[text_check][properties]") {
    CHECK(formatted(Kind::Properties,
                    "  # comment   \n"
                    "a=1\n"
                    "b : 2\n"
                    "c 3\n"
                    "\n"
                    "path\\ with\\ spaces=x\n"
                    "empty\n"
                    "list = one, \\\n"
                    "\t\ttwo, \\\n"
                    "  three\n"
                    "trail = kept  \n"
                    "url=http://x:8080/a=b\n") ==
          "# comment\n"
          "a = 1\n"
          "b = 2\n"
          "c = 3\n"
          "\n"
          "path\\ with\\ spaces = x\n"
          "empty =\n"
          "list = one, \\\n"
          "\t\ttwo, \\\n"
          "\t\tthree\n"
          "trail = kept  \n"
          "url = http://x:8080/a=b\n");
    // duplicates don't stop formatting; a malformed escape does
    CHECK(formatted(Kind::Properties, "a=1\na=2") == "a = 1\na = 2");
    CHECK(refusal(Kind::Properties, "a=\\uzzzz\n") == "Malformed \\uXXXX escape");
}

TEST_CASE("the indentation step is the file's own", "[text_check]") {
    CHECK(indent_of(Kind::Json, "{\n    \"a\": {\n        \"b\": 1\n    }\n}") == "    ");
    CHECK(indent_of(Kind::Json, "{\"a\":1}") == "  ");
    CHECK(indent_of(Kind::Xml, "<a>\n\t<b/>\n\t<c/>\n</a>") == "\t");
    CHECK(indent_of(Kind::Yaml, "a:\n   b: 1\n   c:\n      d: 2\n") == "   ");
    CHECK(indent_of(Kind::Yaml, "a:\n- x: 1\n  y: 2\n") == "  ");
    CHECK(indent_of(Kind::Properties, "a = 1, \\\n        2\n") == "        ");
    CHECK(indent_of(Kind::Properties, "a = 1\n") == "    ");
}

TEST_CASE("real files: the repository's own come out as they are, and formatting twice changes nothing more",
          "[text_check]") {
    const auto read = [](const std::string& rel) {
        std::ifstream in(std::string(FILEEM_REPO_ROOT) + "/" + rel, std::ios::binary);
        REQUIRE(in);
        return std::string(std::istreambuf_iterator<char>(in), {});
    };
    const std::vector<std::pair<Kind, std::string>> files{
        {Kind::Yaml, ".github/workflows/cpp.yml"},
        {Kind::Json, "cpp/CMakePresets.json"},
        {Kind::Json, "cpp/vcpkg.json"},
        {Kind::Properties, "cpp/tests/data/java_session.properties"},
    };
    for (const auto& [kind, rel] : files) {
        CAPTURE(rel);
        const std::string text = read(rel);
        CHECK(problem(kind, text).empty());
        const Formatted once = format(kind, text);
        INFO((once.problem ? once.problem->message : std::string()));
        REQUIRE(once.ok());
        const Formatted twice = format(kind, *once.text);
        REQUIRE(twice.ok());
        CHECK(*twice.text == *once.text);
        if (kind == Kind::Yaml) {
            CHECK(*once.text == text);  // written by hand in the house style: nothing to change
        }
    }
}
