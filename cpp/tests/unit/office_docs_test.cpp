// C++ only (asked for 2026-12-08): PowerPoint and Excel files in the preview, core/office_docs.
#include "core/office_docs.h"

#include <catch2/catch_test_macros.hpp>
#include <map>
#include <string>

using namespace fileem;

namespace {

docx::ReadPart package(std::map<std::string, std::string> parts) {
    return [parts = std::move(parts)](const std::string& name) -> std::optional<std::vector<std::uint8_t>> {
        const auto it = parts.find(name);
        if (it == parts.end()) {
            return std::nullopt;
        }
        return std::vector<std::uint8_t>(it->second.begin(), it->second.end());
    };
}

bool contains(const std::string& s, const std::string& part) {
    return s.find(part) != std::string::npos;
}

constexpr const char* P = R"(xmlns:p="http://schemas.openxmlformats.org/presentationml/2006/main" )"
                          R"(xmlns:a="http://schemas.openxmlformats.org/drawingml/2006/main" )"
                          R"(xmlns:r="http://schemas.openxmlformats.org/officeDocument/2006/relationships")";

std::string slide(const std::string& title, const std::string& body) {
    return std::string("<p:sld ") + P + "><p:cSld><p:spTree>"
           "<p:sp><p:nvSpPr><p:nvPr><p:ph type=\"title\"/></p:nvPr></p:nvSpPr><p:txBody><a:p><a:r><a:t>" + title +
           "</a:t></a:r></a:p></p:txBody></p:sp>"
           "<p:sp><p:nvSpPr><p:nvPr><p:ph idx=\"1\"/></p:nvPr></p:nvSpPr><p:txBody>" + body +
           "</p:txBody></p:sp></p:spTree></p:cSld></p:sld>";
}

}  // namespace

TEST_CASE("a presentation shows its slides in the presentation's order, titles as headings", "[office][pptx]") {
    // slide2.xml is listed first: the order is the presentation's, not the file names'
    const auto read = package({
        {"ppt/presentation.xml", std::string("<p:presentation ") + P +
                                     "><p:sldIdLst><p:sldId id=\"256\" r:id=\"rId7\"/><p:sldId id=\"257\" r:id=\"rId8\"/>"
                                     "</p:sldIdLst></p:presentation>"},
        {"ppt/_rels/presentation.xml.rels",
         "<Relationships><Relationship Id=\"rId7\" Type=\"slide\" Target=\"slides/slide2.xml\"/>"
         "<Relationship Id=\"rId8\" Type=\"slide\" Target=\"/ppt/slides/slide1.xml\"/>"
         "<Relationship Id=\"rId9\" Type=\"hyperlink\" Target=\"https://x\" TargetMode=\"External\"/></Relationships>"},
        {"ppt/slides/slide2.xml",
         slide("Welcome", "<a:p><a:r><a:t>Fish &amp; chips</a:t></a:r></a:p><a:p><a:r><a:t>one</a:t></a:r><a:br/>"
                          "<a:r><a:t>two</a:t></a:r></a:p>")},
        {"ppt/slides/slide1.xml",
         slide("Numbers", "<a:p/></p:txBody></p:sp><p:graphicFrame><a:graphic><a:graphicData><a:tbl>"
                          "<a:tr><a:tc><a:txBody><a:p><a:r><a:t>a</a:t></a:r></a:p></a:txBody></a:tc>"
                          "<a:tc><a:txBody><a:p><a:r><a:t>b</a:t></a:r></a:p></a:txBody></a:tc></a:tr>"
                          "</a:tbl></a:graphicData></a:graphic></p:graphicFrame><p:sp><p:txBody>")},
    });
    const auto doc = office_docs::read_pptx(read);
    REQUIRE(doc);
    CHECK(doc->text == "Slide 1\nWelcome\nFish & chips\none two\n\nSlide 2\nNumbers\na\tb\n");
    CHECK(contains(doc->html, "<h2>Slide 1</h2><h3>Welcome</h3><p>Fish &amp; chips</p><p>one<br>two</p>"));
    CHECK(contains(doc->html, "<table><tr><td>a</td><td>b</td></tr></table>"));
    CHECK_FALSE(doc->truncated);

    CHECK_FALSE(office_docs::read_pptx(package({{"word/document.xml", "<x/>"}})));  // not a presentation
    const auto empty = office_docs::read_pptx(package({{"ppt/presentation.xml", "<p:presentation/>"}}));
    REQUIRE(empty);
    CHECK(empty->text == "(no slides)\n");
}

TEST_CASE("a workbook shows each sheet as a table, strings resolved and cells at their columns", "[office][xlsx]") {
    const auto read = package({
        {"xl/workbook.xml", R"(<workbook xmlns:r="r"><sheets><sheet name="Costs &amp; more" sheetId="1" r:id="rId1"/>)"
                            R"(<sheet name="Empty" sheetId="2" r:id="rId2"/></sheets></workbook>)"},
        {"xl/_rels/workbook.xml.rels", R"(<Relationships><Relationship Id="rId1" Target="worksheets/sheet1.xml"/>)"
                                       R"(<Relationship Id="rId2" Target="worksheets/sheet2.xml"/></Relationships>)"},
        {"xl/sharedStrings.xml", R"(<sst><si><t>Item</t></si><si><r><t>Pr</t></r><r><t>ice</t></r>)"
                                 R"(<rPh><t>hint</t></rPh></si><si><t>Tea</t></si></sst>)"},
        {"xl/worksheets/sheet1.xml",
         R"(<worksheet><sheetData><row r="1"><c r="A1" t="s"><v>0</v></c><c r="C1" t="s"><v>1</v></c></row>)"
         R"(<row r="3"><c r="A3" t="s"><v>2</v></c><c r="B3" t="b"><v>1</v></c><c r="C3"><f>1+1</f><v>2.5</v></c>)"
         R"(<c r="D3" t="inlineStr"><is><t>x&lt;y</t></is></c></row></sheetData></worksheet>)"},
        {"xl/worksheets/sheet2.xml", "<worksheet><sheetData/></worksheet>"},
    });
    const auto doc = office_docs::read_xlsx(read);
    REQUIRE(doc);
    CHECK(doc->text == "Costs & more\nItem\t\tPrice\nTea\tTRUE\t2.5\tx<y\n\nEmpty\n(empty)\n");
    CHECK(contains(doc->html, "<h2>Costs &amp; more</h2><table><tr><th></th><th>A</th><th>B</th><th>C</th><th>D</th>"));
    CHECK(contains(doc->html, "<tr><th>3</th><td>Tea</td><td>TRUE</td><td>2.5</td><td>x&lt;y</td></tr>"));
    CHECK_FALSE(office_docs::read_xlsx(package({})));
}

TEST_CASE("a workbook's rows and columns are bounded", "[office][xlsx]") {
    std::string rows;
    for (std::size_t i = 1; i <= office_docs::MAX_ROWS + 5; ++i) {
        rows += "<row r=\"" + std::to_string(i) + "\"><c r=\"A" + std::to_string(i) + "\"><v>1</v></c></row>";
    }
    rows += "<row r=\"9999\"><c r=\"ZZ1\"><v>far</v></c></row>";
    const auto doc = office_docs::read_xlsx(package({
        {"xl/workbook.xml", R"(<workbook><sheets><sheet name="S" r:id="a"/></sheets></workbook>)"},
        {"xl/_rels/workbook.xml.rels", R"(<Relationships><Relationship Id="a" Target="s.xml"/></Relationships>)"},
        {"xl/s.xml", "<worksheet><sheetData>" + rows + "</sheetData></worksheet>"},
    }));
    REQUIRE(doc);
    CHECK(doc->truncated);
    CHECK_FALSE(contains(doc->text, "far"));
}

// found by fuzz_documents (2026-12-08): a cell closed after its row wrote through the row that had ended
TEST_CASE("a workbook whose cells and rows are badly nested reads without crashing", "[office][xlsx]") {
    const auto doc = office_docs::read_xlsx(package({
        {"xl/workbook.xml", R"(<workbook><sheets><sheet name="S" r:id="a"/></sheets></workbook>)"},
        {"xl/_rels/workbook.xml.rels", R"(<Relationships><Relationship Id="a" Target="s.xml"/></Relationships>)"},
        {"xl/s.xml", R"(<worksheet><sheetData><row r="1"><c r="A1"><v>1</v></row></c><c r="B1"><v>2</v></c>)"
                     R"(<row r="2"><c r="A2"><v>3</v></c></row></sheetData></worksheet>)"},
    }));
    REQUIRE(doc);
    CHECK(doc->text == "S\n3\n");  // the cell cut off by its row's end is dropped, the stray one too
}

TEST_CASE("cell columns and package targets", "[office]") {
    CHECK(office_docs::column_of("A1") == 0u);
    CHECK(office_docs::column_of("ab7") == 27u);
    CHECK(office_docs::column_of("XFD1") == 16383u);
    CHECK_FALSE(office_docs::column_of("XFE1"));
    CHECK_FALSE(office_docs::column_of("12"));
    CHECK(office_docs::resolve_target("ppt", "slides/slide1.xml") == "ppt/slides/slide1.xml");
    CHECK(office_docs::resolve_target("ppt/slides", "../media/a.png") == "ppt/media/a.png");
    CHECK(office_docs::resolve_target("xl", "/xl/worksheets/sheet1.xml") == "xl/worksheets/sheet1.xml");
    CHECK(office_docs::resolve_target("xl", "../../etc/passwd").empty());
    CHECK(office_docs::is_pptx("pptx"));
    CHECK(office_docs::is_xlsx("xlsm"));
    CHECK_FALSE(office_docs::is_xlsx("xls"));
}
