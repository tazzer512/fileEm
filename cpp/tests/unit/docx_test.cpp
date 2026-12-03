// C++ only (asked for 2026-12-02): Word documents in the preview, core/docx.
#include "core/docx.h"

#include <catch2/catch_test_macros.hpp>
#include <map>
#include <string>

using namespace fileem;

namespace {

constexpr const char* NS = R"(xmlns:w="http://schemas.openxmlformats.org/wordprocessingml/2006/main")";

/// A package of these parts (name -> XML).
docx::ReadPart package(std::map<std::string, std::string> parts) {
    return [parts = std::move(parts)](const std::string& name) -> std::optional<std::vector<std::uint8_t>> {
        const auto it = parts.find(name);
        if (it == parts.end()) {
            return std::nullopt;
        }
        return std::vector<std::uint8_t>(it->second.begin(), it->second.end());
    };
}

std::string body(const std::string& inner) {
    return std::string(R"(<?xml version="1.0" encoding="UTF-8" standalone="yes"?><w:document )") + NS + "><w:body>" +
           inner + "</w:body></w:document>";
}

std::string para(const std::string& runs, const std::string& props = {}) {
    return "<w:p>" + (props.empty() ? std::string() : "<w:pPr>" + props + "</w:pPr>") + runs + "</w:p>";
}

std::string run(const std::string& text, const std::string& props = {}) {
    return "<w:r>" + (props.empty() ? std::string() : "<w:rPr>" + props + "</w:rPr>") +
           "<w:t xml:space=\"preserve\">" + text + "</w:t></w:r>";
}

bool contains(const std::string& s, const std::string& part) {
    return s.find(part) != std::string::npos;
}

}  // namespace

TEST_CASE("a Word document's paragraphs, runs and entities become text and HTML", "[docx]") {
    const auto doc = docx::read(package({{"word/document.xml",
                                          body(para(run("Hello ") + run("bold", "<w:b/>") + run(" &amp; ") +
                                                    run("italic", "<w:i/>") + run(" not", "<w:b w:val=\"0\"/>")) +
                                               para(run("a") + "<w:r><w:tab/></w:r>" + run("b") + "<w:r><w:br/></w:r>" +
                                                    run("c &lt;x&gt; &#233;&#x263A;")) +
                                               "<w:p/>" + para(run("end", "<w:u w:val=\"single\"/><w:strike/>")))}}));
    REQUIRE(doc);
    CHECK(doc->text == "Hello bold & italic not\na\tb\nc <x> é☺\n\nend\n");
    CHECK_FALSE(doc->truncated);
    CHECK(contains(doc->html, "<p>Hello <b>bold</b> &amp; <i>italic</i> not</p>"));
    CHECK(contains(doc->html, "c &lt;x&gt; é☺"));
    CHECK(contains(doc->html, "<br>"));
    CHECK(contains(doc->html, "<u><s>end</s></u>"));
}

TEST_CASE("headings come from the styles' names, whatever their localised ids", "[docx]") {
    const std::string styles = std::string("<w:styles ") + NS +
                               R"(><w:style w:type="paragraph" w:styleId="Kop1"><w:name w:val="heading 1"/></w:style>)"
                               R"(<w:style w:type="paragraph" w:styleId="Titel"><w:name w:val="Title"/></w:style>)"
                               R"(<w:style w:type="paragraph" w:styleId="Mine"><w:name w:val="Mine"/>)"
                               R"(<w:pPr><w:outlineLvl w:val="2"/></w:pPr></w:style></w:styles>)";
    const auto doc = docx::read(package(
        {{"word/document.xml", body(para(run("The title"), R"(<w:pStyle w:val="Titel"/>)") +
                                    para(run("Chapter"), R"(<w:pStyle w:val="Kop1"/>)") +
                                    para(run("Level three"), R"(<w:pStyle w:val="Mine"/>)") + para(run("Text")))},
         {"word/styles.xml", styles}}));
    REQUIRE(doc);
    CHECK(contains(doc->html, "<h1>The title</h1>"));
    CHECK(contains(doc->html, "<h1>Chapter</h1>"));
    CHECK(contains(doc->html, "<h3>Level three</h3>"));
    CHECK(contains(doc->html, "<p>Text</p>"));
    CHECK(doc->text == "The title\nChapter\nLevel three\nText\n");
}

TEST_CASE("bullet and numbered lists, nested, from numbering.xml", "[docx]") {
    const std::string numbering =
        std::string("<w:numbering ") + NS +
        R"(><w:abstractNum w:abstractNumId="0"><w:lvl w:ilvl="0"><w:numFmt w:val="bullet"/></w:lvl>)"
        R"(<w:lvl w:ilvl="1"><w:numFmt w:val="decimal"/></w:lvl></w:abstractNum>)"
        R"(<w:abstractNum w:abstractNumId="1"><w:lvl w:ilvl="0"><w:numFmt w:val="decimal"/></w:lvl></w:abstractNum>)"
        R"(<w:num w:numId="1"><w:abstractNumId w:val="0"/></w:num><w:num w:numId="2"><w:abstractNumId w:val="1"/></w:num>)"
        R"(</w:numbering>)";
    const auto item = [](const char* text, int num, int level) {
        return para(run(text), "<w:numPr><w:ilvl w:val=\"" + std::to_string(level) + "\"/><w:numId w:val=\"" +
                                   std::to_string(num) + "\"/></w:numPr>");
    };
    const auto doc = docx::read(package({{"word/document.xml",
                                          body(item("dot", 1, 0) + item("one", 1, 1) + item("two", 1, 1) +
                                               item("dot2", 1, 0) + para(run("between")) + item("first", 2, 0) +
                                               item("second", 2, 0))},
                                         {"word/numbering.xml", numbering}}));
    REQUIRE(doc);
    CHECK(doc->text == "• dot\n  1. one\n  2. two\n• dot2\nbetween\n1. first\n2. second\n");
    CHECK(contains(doc->html, "<ul><li>dot</li><ol><li>one</li><li>two</li></ol><li>dot2</li></ul><p>between</p>"
                              "<ol><li>first</li><li>second</li></ol>"));
}

TEST_CASE("tables, pictures, tracked changes and alternate content", "[docx]") {
    const std::string table = "<w:tbl><w:tblPr/><w:tr><w:tc>" + para(run("A1")) + "</w:tc><w:tc>" + para(run("B1")) +
                              para(run("more")) + "</w:tc></w:tr><w:tr><w:tc>" + para(run("A2")) + "</w:tc><w:tc>" +
                              "<w:p/></w:tc></w:tr></w:tbl>";
    const auto doc = docx::read(package(
        {{"word/document.xml",
          body(para(run("before")) + table +
               para(run("kept ") + "<w:ins><w:r><w:t>new</w:t></w:r></w:ins><w:del><w:r><w:delText>old</w:delText>"
                                   "</w:r></w:del>") +
               para("<w:r><w:drawing><wp:inline><a:graphic>caption</a:graphic></wp:inline></w:drawing></w:r>") +
               para("<mc:AlternateContent><mc:Choice><w:r><w:t>choice</w:t></w:r></mc:Choice><mc:Fallback>"
                    "<w:r><w:t>fallback</w:t></w:r></mc:Fallback></mc:AlternateContent>") +
               para(run("tabs"), "<w:tabs><w:tab w:val=\"left\" w:pos=\"720\"/></w:tabs>"))}}));
    REQUIRE(doc);
    CHECK(doc->text == "before\nA1\tB1 more\nA2\t\nkept new\n[picture]\nchoice\ntabs\n");
    CHECK(contains(doc->html, "<table><tr><td><p>A1</p></td><td><p>B1</p><p>more</p></td></tr>"));
    CHECK_FALSE(contains(doc->html, "old"));
    CHECK_FALSE(contains(doc->html, "caption"));
}

TEST_CASE("no document part, damaged XML and huge documents", "[docx]") {
    CHECK_FALSE(docx::read(package({{"word/styles.xml", "<x/>"}})));
    for (const char* broken : {"", "<", "<w:p", "<w:p><w:r><w:t>open", "&#xFFFFFFFF;<w:t a='>'", "<w:t>&#55296;</w:t>"}) {
        CHECK_NOTHROW(docx::read(package({{"word/document.xml", broken}})));
    }
    std::string many;
    const std::string line = para(run(std::string(1000, 'x')));
    for (int i = 0; i < 1200; ++i) {
        many += line;
    }
    const auto doc = docx::read(package({{"word/document.xml", body(many)}}));
    REQUIRE(doc);
    CHECK(doc->truncated);
    CHECK(doc->text.size() <= docx::MAX_TEXT_BYTES + 1100);
}
