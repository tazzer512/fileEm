// Pages and Numbers documents for the preview (core/iwork, 2026-12-22). The documents are written here, field by field.
#include <bit>
#include <catch2/catch_test_macros.hpp>
#include <string>
#include <vector>

#include "core/iwork.h"
#include "core/preview_text.h"

using namespace fileem;
using iwork::Bytes;

namespace {

// ---- writing protobuf messages; a message is its bytes in a string ----

std::string number(std::uint64_t v) {
    std::string s;
    for (; v >= 0x80; v >>= 7) {
        s += static_cast<char>((v & 0x7F) | 0x80);
    }
    return s + static_cast<char>(v);
}
std::string num(int field, std::uint64_t v) {
    return number(static_cast<std::uint64_t>(field) << 3) + number(v);
}
std::string msg(int field, const std::string& bytes) {
    return number((static_cast<std::uint64_t>(field) << 3) | 2) + number(bytes.size()) + bytes;
}
std::string ref(int field, std::uint64_t id) {
    return msg(field, num(1, id));
}
std::string little(std::uint64_t v, int n) {
    std::string s;
    for (int i = 0; i < n; ++i) {
        s += static_cast<char>(v >> (8 * i));
    }
    return s;
}
std::string object(std::uint64_t id, std::uint32_t type, const std::string& data) {
    const std::string info = num(1, id) + msg(2, num(1, type) + num(3, data.size()));
    return number(info.size()) + info + data;
}

/// Apple's Snappy framing, every block one literal.
Bytes iwa(const std::string& data) {
    Bytes out;
    for (std::size_t at = 0; at < data.size(); at += 1000) {
        const std::string part = data.substr(at, 1000);
        const std::string block = number(part.size()) + static_cast<char>(61 << 2) + little(part.size() - 1, 2) + part;
        const std::string head = std::string(1, '\0') + little(block.size(), 3);
        out.insert(out.end(), head.begin(), head.end());
        out.insert(out.end(), block.begin(), block.end());
    }
    return out;
}

Bytes bytes(const std::string& s) {
    return {s.begin(), s.end()};
}

/// An attribute table: from a character on, which object holds.
std::string runs(int field, const std::vector<std::pair<std::uint64_t, std::uint64_t>>& of) {
    std::string s;
    for (const auto& [from, id] : of) {
        s += msg(1, num(1, from) + (id != 0 ? ref(2, id) : ""));
    }
    return msg(field, s);
}

/// A cell of storage version 5: its flags and the values they announce.
std::string cell(int type, std::uint32_t flags, const std::string& values) {
    return std::string{'\5', static_cast<char>(type)} + std::string(6, '\0') + little(flags, 4) + values;
}
std::string decimal(std::uint64_t digits, int power, bool negative) {
    const int biased = power + 0x1820;
    return little(digits, 8) + std::string(6, '\0') + static_cast<char>((biased & 0x7F) << 1) +
           static_cast<char>((biased >> 7) | (negative ? 0x80 : 0));
}
std::string real(double v) {
    return little(std::bit_cast<std::uint64_t>(v), 8);
}

/// A row of a tile; an empty string is a cell that isn't there.
std::string row(std::uint64_t index, const std::vector<std::string>& cells, bool old = false) {
    std::string data, offsets;
    for (const std::string& c : cells) {
        offsets += little(c.empty() ? 0xFFFF : data.size(), 2);
        data += c;
    }
    return msg(5, num(1, index) + msg(old ? 3 : 6, data) + msg(old ? 4 : 7, offsets));
}

/// The objects of a table: its info (what a sheet or text names) is `id`.
std::string table(std::uint64_t id, const std::string& name, const std::string& rows, const std::string& strings = {},
                  const std::string& formats = {}) {
    const std::string store = msg(3, msg(1, num(1, 0) + ref(2, id + 2))) + ref(4, id + 3) + ref(22, id + 4);
    return object(id, 6000, ref(2, id + 1)) + object(id + 1, 6001, msg(4, store) + msg(8, name)) + object(id + 2, 6002, rows) +
           object(id + 3, 6005, strings) + object(id + 4, 6005, formats);
}
std::string entry(std::uint32_t key, const std::string& s) {
    return msg(3, num(1, key) + msg(3, s));
}
std::string format(std::uint32_t key, const std::string& f) {
    return msg(3, num(1, key) + msg(6, f));
}

iwork::Result numbers(const std::string& objects) {
    return iwork::read({{"Index/Document.iwa", iwa(objects)}}, true);
}
iwork::Result pages(const std::string& objects) {
    return iwork::read({{"Index/Document.iwa", iwa(objects)}}, false);
}

}  // namespace

TEST_CASE("Pages and Numbers files are documents, and only their content is read", "[iwork]") {
    CHECK(preview::kind_of("pages", false) == preview::Kind::Office);
    CHECK(preview::kind_of("numbers", false) == preview::Kind::Office);
    CHECK(iwork::wanted("Index/Document.iwa"));
    CHECK(iwork::wanted("Index/Tables/Tile-12.iwa"));
    CHECK(iwork::wanted("Index/CalculationEngine.iwa"));  // tables can stand in it
    CHECK(iwork::wanted("QuickLook/Preview.pdf"));
    CHECK_FALSE(iwork::wanted("Index/ViewState.iwa"));
    CHECK_FALSE(iwork::wanted("Data/photo.jpg"));
}

TEST_CASE("an .iwa part unpacks: literals, copies that overlap, and nothing past its end or the limit", "[iwork]") {
    // "abc", then 6 bytes from 3 back, then 4 more by a copy with a two-byte distance
    const std::string block = std::string("\x0d", 1) + "\x08" + "abc" + std::string("\x09\x03", 2) + std::string("\x0e\x03\x00", 3);
    const std::string file = std::string("\0", 1) + little(block.size(), 3) + block;
    const auto out = iwork::unpack(bytes(file), 100);
    REQUIRE(out);
    CHECK(std::string(out->begin(), out->end()) == "abcabcabcabca");
    CHECK_FALSE(iwork::unpack(bytes(file), 12));
    CHECK_FALSE(iwork::unpack(bytes(file.substr(0, file.size() - 1)), 100));
    std::string far = file;
    far[10] = 4;  // from before the start
    CHECK_FALSE(iwork::unpack(bytes(far), 100));
    CHECK_FALSE(iwork::unpack(bytes("PK"), 100));
}

TEST_CASE("a Pages document's headings, looks, lists, deletions and tables", "[iwork]") {
    // the é is one UTF-16 unit and the emoji two: what follows them must still get its own style
    const std::string text = "Plan\nCafé \xf0\x9f\x98\x80 bold gone.\nfirst\nsecond\n\xef\xbf\xbc\nend";
    const std::string storage = num(1, 0) + msg(3, text) + runs(5, {{0, 20}, {5, 21}}) + msg(6, "") +
                                runs(7, {{0, 0}, {24, 22}, {37, 23}}) + runs(8, {{13, 24}, {17, 0}}) + runs(9, {{37, 30}}) +
                                runs(22, {{17, 31}, {22, 0}});
    const auto named = [](const std::string& name) { return msg(1, msg(1, name)); };
    const std::string all = object(10, 2001, storage) + object(11, 2001, num(1, 1) + msg(3, "a header")) +
                            object(20, 2022, msg(1, ref(3, 25))) + object(25, 2022, named("Heading 1")) +
                            object(21, 2022, named("Body")) + object(22, 2023, msg(1, "") + num(11, 3)) +
                            object(23, 2023, msg(1, "") + num(11, 0)) + object(24, 2021, msg(1, "") + msg(11, num(1, 1))) +
                            object(30, 2003, ref(1, 40)) + object(31, 2060, "") +
                            table(40, "T", row(0, {cell(3, 8, little(1, 4)), cell(3, 8, little(2, 4))}),
                                  entry(1, "left") + entry(2, "a<b"));
    const auto r = pages(all);
    REQUIRE(r.document);
    CHECK(r.document->text == "Plan\nCafé \xf0\x9f\x98\x80 bold.\n1. first\n2. second\nleft\ta<b\nend\n");
    CHECK(r.document->html.find("<h1>Plan</h1>") != std::string::npos);
    CHECK(r.document->html.find("<b>bold</b>") != std::string::npos);
    CHECK(r.document->html.find("<td>a&lt;b</td>") != std::string::npos);
    CHECK(r.document->html.find("a header") == std::string::npos);
}

TEST_CASE("a Numbers document's sheets, tables and values", "[iwork]") {
    const std::string rows =
        row(0, {cell(3, 8, little(1, 4)), "", cell(5, 4, real(86400 * 31))}) +
        row(1, {cell(2, 0x2001, decimal(12345678, -2, true) + little(7, 4)),  // the format says two decimals, grouped
                cell(2, 0x2001, decimal(25, -2, false) + little(8, 4)),       // a percentage
                cell(2, 0x2001, decimal(5, 0, false) + little(9, 4))}) +      // money
        row(3, {cell(6, 2, real(1)), cell(7, 2, real(3725)), cell(8, 0, ""), cell(2, 1, decimal(1, -1, false))});
    const std::string formats = format(7, num(1, 256) + num(2, 2) + num(5, 1)) + format(8, num(1, 258) + num(2, 0)) +
                                format(9, num(1, 257) + num(2, 2) + msg(3, "EUR"));
    // the second table stands in a group, which names itself too
    const std::string all = object(1, 1, ref(1, 2) + ref(1, 3)) + object(2, 2, msg(1, "First") + ref(2, 10) + ref(2, 30)) +
                            object(3, 2, msg(1, "Empty")) + table(10, "Costs", rows, entry(1, "Name"), formats) +
                            object(30, 3008, ref(2, 30) + ref(2, 40)) +
                            table(40, "Old", row(0, {std::string("\1\3\0\0\x10\0\0\0", 8) + little(1, 4)}, true), entry(1, "2013"));
    const auto r = numbers(all);
    REQUIRE(r.document);
    CHECK(r.document->text ==
          "First\nCosts\nName\t\t2001-02-01\n-123,456.78\t25%\tEUR 5.00\nTRUE\t1h 2m 5s\t#ERROR\t0.1\nOld\n2013\n\nEmpty\n");
    CHECK(r.document->html.find("<tr><th>4</th><td>TRUE</td>") != std::string::npos);  // the empty row keeps its number
    CHECK_FALSE(r.document->truncated);
}

TEST_CASE("a Numbers table that names one tile over and over is read a bounded number of times", "[iwork]") {
    std::string tiles;
    for (int i = 0; i < 20000; ++i) {
        tiles += msg(1, num(1, 0) + ref(2, 12));
    }
    std::string big;
    for (int i = 0; i < 20000; ++i) {
        big += row(1, {cell(3, 8, little(9, 4))});  // names a string that isn't there
    }
    const auto r = numbers(object(1, 1, ref(1, 2)) + object(2, 2, msg(1, "S") + ref(2, 10)) + object(10, 6000, ref(2, 11)) +
                           object(11, 6001, msg(4, msg(3, tiles)) + msg(8, "T")) + object(12, 6002, big));
    REQUIRE(r.document);
    CHECK(r.document->truncated);
}

TEST_CASE("an iWork '09 Pages document: its own pages, else its text without footnotes and templates", "[iwork]") {
    const std::string xml =
        "<sl:document><sf:paragraphstyle sfa:ID=\"p1\" sf:name=\"Heading 2\" sf:ident=\"h\"/>"
        "<sl:section-prototypes><sf:text-storage sf:kind=\"body\"><sf:p>template</sf:p></sf:text-storage></sl:section-prototypes>"
        "<sf:text-storage sf:kind=\"header\"><sf:p>header</sf:p></sf:text-storage>"
        "<sf:text-storage sf:kind=\"body\"><sf:footnotes><sf:footnote><sf:p>a note</sf:p></sf:footnote></sf:footnotes>"
        "<sf:text-body><sf:p sf:style=\"p1\">Head</sf:p><sf:p>one &amp; <sf:span>two</sf:span><sf:br/></sf:p>"
        "</sf:text-body></sf:text-storage></sl:document>";
    const auto text = iwork::read({{"index.xml", bytes(xml)}}, false);
    REQUIRE(text.document);
    CHECK(text.document->text == "Head\none & two\n");
    CHECK(text.document->html.find("<h2>Head</h2>") != std::string::npos);
    const auto drawn = iwork::read({{"index.xml", bytes(xml)}, {"QuickLook/Preview.pdf", bytes("%PDF")}}, false);
    CHECK_FALSE(drawn.document);
    CHECK(drawn.pdf == bytes("%PDF"));
}

TEST_CASE("an iWork '09 Numbers document: the cells at their places, without the template's tables", "[iwork]") {
    const std::string xml =
        "<ls:document><sf:tabular-model sf:name=\"Unnamed\"><sf:datasource><sf:n sf:v=\"9\"/></sf:datasource></sf:tabular-model>"
        "<ls:workspace ls:workspace-name=\"Sheet A\"><sf:tabular-model sf:name=\"T\"><sf:datasource>"
        "<sf:t sf:ct=\"0\"><sf:ct sfa:s=\"Tea\"/></sf:t><sf:n sf:ct=\"2\" sf:v=\"1.5\"/>"  // two to the right
        "<sf:d sf:ct=\"254\" sf:cell-date=\"0\"/>"                                          // a row down, two back
        "<sf:du sf:du=\"90\"/><sf:t><sf:ct><sf:so><sf:p>rich</sf:p><sf:p>text</sf:p></sf:so></sf:ct></sf:t>"
        "</sf:datasource></sf:tabular-model></ls:workspace></ls:document>";
    const auto r = iwork::read({{"index.xml", bytes(xml)}}, true);
    REQUIRE(r.document);
    CHECK(r.document->text == "Sheet A\nT\nTea\t\t1.5\n2001-01-01\t1m 30s\trich text\n");
}

TEST_CASE("an iWork document without readable content: its picture, or why there is nothing", "[iwork]") {
    CHECK(iwork::read({{"Index/Document.iwa", bytes("damaged")}, {"preview.jpg", bytes("jpeg")}}, true).picture == bytes("jpeg"));
    CHECK(iwork::read({{".iwph", bytes("x")}, {"Index/Document.iwa", bytes("secret")}}, false).why_not ==
          "It is protected with a password.");
    CHECK_FALSE(iwork::read({}, false).why_not.empty());
    CHECK(iwork::read({{"Index/Document.iwa", bytes("damaged")}}, false).why_not == "There is nothing in it that can be shown.");
}
