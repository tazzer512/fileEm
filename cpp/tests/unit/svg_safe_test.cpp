// SVG drawings made safe before anything draws them (core/svg_safe).
#include <catch2/catch_test_macros.hpp>
#include <string>

#include "core/svg_safe.h"

using namespace fileem;

namespace {

std::string svg(const std::string& inside, const std::string& before = "") {
    return before + "<svg xmlns=\"http://www.w3.org/2000/svg\" xmlns:xlink=\"http://www.w3.org/1999/xlink\" "
                    "width=\"10\" height=\"10\">" + inside + "</svg>";
}

}  // namespace

TEST_CASE("a drawing's links to anything outside it are blanked, the rest stays", "[svg]") {
    const std::string plain = svg("<defs><linearGradient id=\"g\"/></defs><rect fill=\"url(#g)\"/><use xlink:href='#g'/>");
    CHECK(svg_safe::prepare(plain) == plain);
    const std::string png = svg("<image href=\"data:image/png;base64,iVBORw0KGgoAAAA\"/>");
    CHECK(svg_safe::prepare(png) == png);
    for (const std::string link : {"/etc/passwd", "file:///tmp/x.png", "x.svg", "http://example.org/a.png", "&x;",
                                   "&#47;tmp/x", "data:image/svg+xml;base64,PHN2Zz4", "data:image/png;base64,PHN2Zz4",
                                   "data:image/png,iVBORw0KGgo"}) {
        INFO(link);
        for (const std::string name : {"href", "xlink:href", "x:href"}) {
            const auto safe = svg_safe::prepare(svg("<image " + name + "=\"" + link + "\" id='a>b'/>"));
            REQUIRE(safe.has_value());
            CHECK(safe->find(link) == std::string::npos);
            CHECK(safe->size() == svg("<image " + name + "=\"" + link + "\" id='a>b'/>").size());
            CHECK(safe->find("id='a>b'") != std::string::npos);
        }
    }
}

TEST_CASE("a drawing can't hide a link from the check by how it is written", "[svg]") {
    const std::string image = "<image href=\"/tmp/pipe\"/>";
    // Qt opens a style sheet's file
    for (const std::string sheet : {"<?xml-stylesheet type=\"text/css\" href=\"/tmp/pipe\"?>", "<?xml-stylesheet href='/tmp/pipe' ?>"}) {
        for (const std::string& text : {svg("<g/>", sheet), svg("<g/>", "<?xml version=\"1.0\"?>" + sheet), svg(sheet)}) {
            const auto safe = svg_safe::prepare(text);
            REQUIRE(safe.has_value());
            CHECK(safe->size() == text.size());
            CHECK(safe->find("pipe") == std::string::npos);
        }
    }
    // comments that are none: the link after them is seen
    for (const std::string& text : {svg("<?x > <!-- ?>" + image + "<!-- -->"),
                                    svg(image + "<!-- -->", "<!DOCTYPE svg SYSTEM \"a><!--\">"),
                                    svg(image + "<!-- -->", "<!DOCTYPE svg [<?x ]><!-- ?>]>"),
                                    svg("<![CDATA[<!--]]>" + image + "<!-- -->")}) {
        INFO(text);
        const auto safe = svg_safe::prepare(text);
        REQUIRE(safe.has_value());
        CHECK(safe->find("pipe") == std::string::npos);
    }
    // links by default
    CHECK_FALSE(svg_safe::prepare(svg("<image/>", "<!DOCTYPE svg [<!ATTLIST image href CDATA \"/tmp/pipe\">]>")).has_value());
    // markup that is no XML, the first as the fuzzer found it
    for (const std::string& inside : {std::string("<CT\"d)e href=\"da.T)'/>\"rfp'>"), std::string("<g a=b/>"), std::string("<g a='<'/>"),
                                      std::string("<g a=\"1\"b=\"2\"/>"), std::string("<g a/>"), std::string("< g/>"),
                                      std::string("<!-- never closed"), std::string("<!ELEMENT g>")}) {
        INFO(inside);
        CHECK_FALSE(svg_safe::prepare(svg(inside)).has_value());
    }
    // encodings that write other things with the same bytes
    CHECK(svg_safe::prepare(svg("<g/>", "\xEF\xBB\xBF<?xml version='1.0' encoding='UTF-8'?>\n<!-- made by hand -->")).has_value());
    CHECK_FALSE(svg_safe::prepare(svg("<g/>", "<?xml version='1.0' encoding='ISO-2022-JP'?>")).has_value());
}

TEST_CASE("a drawing that repeats, nests or uses itself without end is refused", "[svg]") {
    // twenty lines that draw a million things
    const auto doubled = [](int levels) {
        std::string s = "<g id=\"l0\"><rect/></g>";
        for (int i = 1; i <= levels; ++i) {
            const std::string use = "<use href=\"#l" + std::to_string(i - 1) + "\"/>";
            s += "<g id=\"l" + std::to_string(i) + "\">" + use + use + "</g>";
        }
        return svg(s);
    };
    CHECK(svg_safe::prepare(doubled(8)).has_value());
    CHECK_FALSE(svg_safe::prepare(doubled(8), 100).has_value());
    CHECK_FALSE(svg_safe::prepare(doubled(40)).has_value());
    // through patterns, by an attribute, a style and the style sheet
    CHECK_FALSE(svg_safe::prepare(svg("<pattern id=\"p\"><rect fill=\"url(#p)\"/></pattern>")).has_value());
    CHECK_FALSE(svg_safe::prepare(svg("<pattern id=\"p\"><rect style=\"fill:url( '#p' )\"/></pattern>")).has_value());
    std::string many = "<style>.a{fill:url(#p)}</style><pattern id=\"p\">";
    for (int i = 0; i < 700; ++i) {
        many += "<rect/>";
    }
    many += "</pattern>";
    CHECK(svg_safe::prepare(svg(many + "<rect class=\"a\"/>"), 2'000'000).has_value());
    CHECK_FALSE(svg_safe::prepare(svg(many + "<rect class=\"a\"/>")).has_value());
    // deep
    std::string deep;
    for (int i = 0; i < 100'000; ++i) {
        deep += "<g>";
    }
    CHECK_FALSE(svg_safe::prepare(svg(deep)).has_value());
}

TEST_CASE("entities: text yes, elements, other entities and files no; what isn't an SVG is refused", "[svg]") {
    const auto with = [](const std::string& entity) {
        return svg("<text>&a;</text>", "<?xml version=\"1.0\"?><!DOCTYPE svg [<!ENTITY " + entity + ">]>");
    };
    CHECK(svg_safe::prepare(with("a \"http://ns.adobe.com/x/\"")).has_value());
    CHECK_FALSE(svg_safe::prepare(with("a \"&lt;image/>\"")).has_value());
    CHECK_FALSE(svg_safe::prepare(with("a '<image href=\"x\"/>'")).has_value());
    CHECK_FALSE(svg_safe::prepare(with("a SYSTEM \"file:///etc/passwd\"")).has_value());
    CHECK_FALSE(svg_safe::prepare(with("a \"open")).has_value());
    CHECK_FALSE(svg_safe::prepare("").has_value());
    CHECK_FALSE(svg_safe::prepare("<html><body/></html>").has_value());
    CHECK_FALSE(svg_safe::prepare(std::string("<\0s\0v\0g\0>\0", 10)).has_value());
    const std::string whole = svg("<use href=\"#a\" fill=\"url(#b)\"/><style>x{y:url(#a)}</style><g id=\"a\"/>", "<!DOCTYPE svg [<!ENTITY a \"b\">]>");
    for (std::size_t n = 0; n <= whole.size(); ++n) {
        static_cast<void>(svg_safe::prepare(whole.substr(0, n)));  // cut anywhere: no crash
    }
}
