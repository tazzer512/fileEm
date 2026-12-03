// C++ only (asked for 2026-12-02): syntax colours in the text preview, core/syntax.
#include "core/syntax.h"

#include <catch2/catch_test_macros.hpp>
#include <string>
#include <utility>

using namespace fileem::syntax;

namespace {

std::u16string u(std::string_view s) {
    return {s.begin(), s.end()};
}

/// The coloured pieces of `lines` as "kind:text" words, line by line, the state carried along.
std::vector<std::string> pieces(const Language& l, std::initializer_list<std::string_view> lines) {
    static constexpr const char* NAMES[] = {"comment", "string", "number",    "keyword", "literal",
                                            "key",     "tag",    "attribute", "section", "meta"};
    std::vector<std::string> out;
    int state = 0;
    for (const std::string_view line : lines) {
        std::vector<Span> spans;
        state = highlight(l, u(line), state, spans);
        std::size_t last_end = 0;
        for (const Span& s : spans) {
            REQUIRE(s.start >= last_end);  // in order, never overlapping
            REQUIRE(s.start + s.length <= line.size());
            last_end = s.start + s.length;
            out.push_back(std::string(NAMES[static_cast<int>(s.kind)]) + ":" + std::string(line.substr(s.start, s.length)));
        }
    }
    return out;
}

const Language& lang(std::string_view file) {
    const Language* l = language_for(file);
    REQUIRE(l != nullptr);
    return *l;
}

using V = std::vector<std::string>;

}  // namespace

TEST_CASE("languages are known by extension or by name, case ignored", "[syntax]") {
    CHECK(name(lang("main.cpp")) == "C++");
    CHECK(name(lang("Widget.H")) == "C++");
    CHECK(name(lang("App.java")) == "Java");
    CHECK(name(lang("script.py")) == "Python");
    CHECK(name(lang("lib.rs")) == "Rust");
    CHECK(name(lang("index.tsx")) == "TypeScript");
    CHECK(name(lang("pom.xml")) == "XML");
    CHECK(name(lang("page.html")) == "XML");
    CHECK(name(lang("package.json")) == "JSON");
    CHECK(name(lang("ci.yml")) == "YAML");
    CHECK(name(lang("app.properties")) == "Properties");
    CHECK(name(lang("setup.cfg")) == "Properties");
    CHECK(name(lang("Cargo.toml")) == "TOML");
    CHECK(name(lang("Makefile")) == "Makefile");
    CHECK(name(lang("Dockerfile.dev")) == "Dockerfile");
    CHECK(name(lang("CMakeLists.txt")) == "CMake");
    CHECK(name(lang(".bashrc")) == "Shell");
    CHECK(name(lang(".env.local")) == "Properties");
    CHECK(language_for("notes.txt") == nullptr);
    CHECK(language_for("app.log") == nullptr);  // logs have their own colours
    CHECK(language_for("README") == nullptr);
    CHECK(language_for("archive.") == nullptr);
}

TEST_CASE("code: comments, strings, numbers, keywords, literals and preprocessor lines", "[syntax]") {
    CHECK(pieces(lang("a.cpp"), {"#include <vector>", "int x = 42; // the answer",
                                 "return s == \"a \\\" b\" ? true : nullptr;"}) ==
          V{"meta:#include", "keyword:int", "number:42", "comment:// the answer", "keyword:return",
            "string:\"a \\\" b\"", "literal:true", "literal:nullptr"});
    // block comments span lines; a name holding a keyword or a digit is no keyword or number
    CHECK(pieces(lang("a.java"), {"/* one", "two */ int interval1 = 0x1F;", "@Override"}) ==
          V{"comment:/* one", "comment:two */", "keyword:int", "number:0x1F", "meta:@Override"});
    CHECK(pieces(lang("a.c"), {"double d = 1.5e-3;"}) == V{"keyword:double", "number:1.5e-3"});
}

TEST_CASE("code: strings that span lines, and an apostrophe that is no string", "[syntax]") {
    CHECK(pieces(lang("a.py"), {"def f():", "    \"\"\"Doc", "    more\"\"\"", "    return None  # done"}) ==
          V{"keyword:def", "string:\"\"\"Doc", "string:    more\"\"\"", "keyword:return", "literal:None",
            "comment:# done"});
    CHECK(pieces(lang("a.js"), {"const s = `a", "b` + 'c';"}) ==
          V{"keyword:const", "string:`a", "string:b`", "string:'c'"});
    // where ' quotes one character, a lifetime or a generic's apostrophe starts no string
    CHECK(pieces(lang("a.rs"), {"fn f<'a>(x: &'a str) -> char { let c = '\\n'; 'x' }"}) ==
          V{"keyword:fn", "keyword:let", "string:'\\n'", "string:'x'"});
}

TEST_CASE("shell, SQL and CMake: variables, # only after a space, keywords in any case", "[syntax]") {
    CHECK(pieces(lang("a.sh"), {"if [ -n \"$HOME\" ]; then echo ${#x} $1 # note; fi"}) ==
          V{"keyword:if", "string:\"$HOME\"", "keyword:then", "attribute:${#x}", "number:1", "comment:# note; fi"});
    CHECK(pieces(lang("q.sql"), {"SELECT name FROM t WHERE id = 'it''s' -- x"}) ==
          V{"keyword:SELECT", "keyword:FROM", "keyword:WHERE", "string:'it'", "string:'s'", "comment:-- x"});
    CHECK(pieces(lang("CMakeLists.txt"), {"SET(dir ${CMAKE_SOURCE_DIR} ON) # x"}) ==
          V{"keyword:SET", "attribute:${CMAKE_SOURCE_DIR}", "literal:ON", "comment:# x"});
}

TEST_CASE("JSON: keys, strings, numbers and literals", "[syntax]") {
    CHECK(pieces(lang("a.json"), {"{\"name\": \"fileEm\", \"n\" : -1.5, \"ok\": true, \"x\": null}"}) ==
          V{"key:\"name\"", "string:\"fileEm\"", "key:\"n\"", "number:1.5", "key:\"ok\"", "literal:true", "key:\"x\"",
            "literal:null"});
}

TEST_CASE("YAML: keys, list items, plain and quoted values, comments, anchors", "[syntax]") {
    CHECK(pieces(lang("a.yaml"), {"--- # doc", "name: fileEm  # the app", "  - run: make test", "    count: 3",
                                  "    on: [push, 'pr', 2]", "url: http://x.org/a#b", "base: &b {a: true}",
                                  "\"quoted key\": yes", "- plain item"}) ==
          V{"meta:---", "comment:# doc", "key:name", "string:fileEm", "comment:# the app", "key:run",
            "string:make test", "key:count", "number:3", "key:on", "string:'pr'", "number:2", "key:url",
            "string:http://x.org/a#b", "key:base", "meta:&b", "literal:true", "key:\"quoted key\"", "literal:yes",
            "string:plain item"});
}

TEST_CASE("properties, INI and TOML: comments, sections, keys and values", "[syntax]") {
    CHECK(pieces(lang("a.properties"), {"# comment", "! also", "app.name = File\\:Em", "port: 8080",
                                        "list = a, \\", "  b", "flag=true"}) ==
          V{"comment:# comment", "comment:! also", "key:app.name", "string:File\\:Em", "key:port", "number:8080",
            "key:list", "string:a, \\", "string:b", "key:flag", "literal:true"});
    CHECK(pieces(lang("a.ini"), {"[section] ; why", "; note", "key=value"}) ==
          V{"section:[section]", "comment:; why", "comment:; note", "key:key", "string:value"});
    CHECK(pieces(lang("Cargo.toml"), {"[[bin]]", "name = \"fileem\" # x", "lto = true", "doc = \"\"\"a", "b\"\"\"",
                                      "n = 3"}) ==
          V{"section:[[bin]]", "key:name", "string:\"fileem\"", "comment:# x", "key:lto", "literal:true", "key:doc",
            "string:\"\"\"a", "string:b\"\"\"", "key:n", "number:3"});
}

TEST_CASE("XML and HTML: tags, attributes, values, comments, CDATA, entities, tags across lines", "[syntax]") {
    CHECK(pieces(lang("a.xml"), {"<?xml version=\"1.0\"?>", "<!-- a", "b --><a href='x'>T &amp; U</a>",
                                 "<img", "  src=\"p.png\"/>", "<![CDATA[ <raw> ]]>", "<!DOCTYPE html>"}) ==
          V{"meta:<?xml", "attribute:version", "string:\"1.0\"", "meta:?>", "comment:<!-- a", "comment:b -->", "tag:<a",
            "attribute:href", "string:'x'", "tag:>", "literal:&amp;", "tag:</a", "tag:>", "tag:<img",
            "attribute:src", "string:\"p.png\"", "tag:/>", "meta:<![CDATA[", "string: <raw> ]]>",
            "meta:<!DOCTYPE html>"});
}

TEST_CASE("lines with nothing to colour, and odd ones, give no spans and never overrun", "[syntax]") {
    for (const char* file : {"a.cpp", "a.py", "a.json", "a.yaml", "a.ini", "a.toml", "a.xml", "a.sh", "a.sql"}) {
        const Language& l = lang(file);
        for (const char* line : {"", " ", "\"", "'", "<", "<!--", "&", "#", "/*", "\"\"\"", "[", "key:", ":", "=",
                                 "\\", "$", "${", "@", "0x", "1e", "- ", "---", "<a b=\"c", "`"}) {
            CHECK_NOTHROW(pieces(l, {line, line}));
        }
    }
}
