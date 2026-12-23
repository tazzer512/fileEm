// The preview's documents, certificates, PDFs, mail, Markdown and Java classes, inside a real main window (preview_fixture.h).
#include <QCoreApplication>
#include <QPdfView>
#include <QPointer>
#include <QTextBrowser>
#include <QTextDocument>
#include <QToolButton>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <cstdio>
#include <fstream>

#include "core/fs_util.h"
#include "core/model3mf.h"
#include "core/preview_lines.h"
#include "core/preview_text.h"
#include "core/preview_zoom.h"
#include "preview_fixture.h"
#include "ui/mdi.h"
#include "ui/preview_window.h"

using namespace fileem;
using fileem::testing::TempDir;
using ui::PreviewPane;
using namespace fileem::preview_tests;
namespace fs = std::filesystem;
namespace pv = fileem::preview_view;

// Asked for 2026-12-02: Markdown shows rendered by default; the button switches to the text and back.
// Asked for 2026-12-02: a Word document shows as rich text, with the button to its plain text; read-only.
TEST_CASE("a Word document shows as rich text, with its plain text a click away", "[ui][qt][preview][docx]") {
    Fixture f;
    const std::string ns = R"(xmlns:w="http://schemas.openxmlformats.org/wordprocessingml/2006/main")";
    const std::string document = "<w:document " + ns +
                                 "><w:body><w:p><w:pPr><w:pStyle w:val=\"Kop1\"/></w:pPr><w:r><w:t>Report</w:t></w:r>"
                                 "</w:p><w:p><w:r><w:rPr><w:b/></w:rPr><w:t>Bold</w:t></w:r><w:r><w:t> text</w:t>"
                                 "</w:r></w:p></w:body></w:document>";
    const std::string styles = "<w:styles " + ns +
                               "><w:style w:styleId=\"Kop1\"><w:name w:val=\"heading 1\"/></w:style></w:styles>";
    write_bytes(f.dir / "report.docx", fixtures::zip_store({{"word/document.xml", fixtures::text(document)},
                                                           {"word/styles.xml", fixtures::text(styles)}}));
    write_bytes(f.dir / "broken.docx", fixtures::text("not a zip"));
    f.start();
    f.on();
    f.select("report.docx");
    REQUIRE(wait_for([&] { return f.pane().shows_document(); }));
    CHECK(f.pane().content() == PreviewPane::Content::Markdown);  // the rich text view
    CHECK(f.pane().markdown_text().contains(QStringLiteral("Bold text")));
    CHECK(f.pane().markdown_view()->toHtml().contains(QStringLiteral("font-weight")));  // bold kept
    QToolButton* toggle = f.pane().button(QStringLiteral("preview-markdown"));
    REQUIRE(toggle->isVisibleTo(&f.pane()));
    toggle->click();
    CHECK(f.pane().content() == PreviewPane::Content::Text);
    CHECK(f.pane().text() == QStringLiteral("Report\nBold text\n"));
    QToolButton* edit = f.pane().button(QStringLiteral("preview-edit"));
    CHECK_FALSE(edit->isEnabled());  // never written back
    CHECK(edit->toolTip() == QStringLiteral("A Word document can't be edited here."));
    toggle->click();

    f.select("broken.docx");  // not a package: a message, no crash
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Message; }));
}

// Asked for 2026-12-08: a certificate file shows its details decoded, its PEM text a click away.
TEST_CASE("a certificate shows its details, with its text a click away", "[ui][qt][preview][x509]") {
    Fixture f;
    const fs::path data = fs::path(FILEEM_TEST_DATA) / "x509";
    std::filesystem::copy_file(data / "server.pem", f.dir / "server.crt");
    std::filesystem::copy_file(data / "ca-ec.der", f.dir / "ca.der");
    write(f.dir / "key.pem", "-----BEGIN PRIVATE KEY-----\nAAAA\n-----END PRIVATE KEY-----\n");
    f.start();
    f.on();
    f.select("server.crt");
    REQUIRE(wait_for([&] { return f.pane().shows_document(); }));
    CHECK(f.pane().content() == PreviewPane::Content::Markdown);
    const QString details = f.pane().markdown_text();
    CHECK(details.contains(QStringLiteral("test.example")));
    CHECK(details.contains(QStringLiteral("1A:2B:3C")));
    CHECK(details.contains(QStringLiteral("2036-12-05 09:58:28 UTC")));
    QToolButton* toggle = f.pane().button(QStringLiteral("preview-markdown"));
    REQUIRE(toggle->isVisibleTo(&f.pane()));
    toggle->click();
    CHECK(f.pane().content() == PreviewPane::Content::Text);
    CHECK(f.pane().text().startsWith(QStringLiteral("-----BEGIN CERTIFICATE-----")));  // the file itself
    CHECK(toggle->toolTip() == QStringLiteral("Show the certificate's details"));
    CHECK(f.pane().button(QStringLiteral("preview-edit"))->toolTip() ==
          QStringLiteral("A certificate is shown decoded; it can't be edited here."));
    toggle->click();

    // DER: binary, so its text is the details too
    f.select("ca.der");
    REQUIRE(wait_for([&] { return f.pane().shows_document() && f.pane().markdown_text().contains(QStringLiteral("Test CA")); }));
    toggle->click();
    CHECK(f.pane().text().startsWith(QStringLiteral("Certificate\n  Common name            Test CA\n")));
    toggle->click();

    // a .pem without a certificate is just text, editable as before
    f.select("key.pem");
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Text && f.pane().text().contains(QStringLiteral("PRIVATE KEY")); }));
    CHECK_FALSE(f.pane().shows_document());
    CHECK(f.pane().button(QStringLiteral("preview-edit"))->isEnabled());
}

// Asked for 2026-12-08: PowerPoint and Excel files show as rich text too, read-only.
TEST_CASE("a presentation and a workbook show as rich text", "[ui][qt][preview][docx]") {
    Fixture f;
    const std::string p = R"(xmlns:p="p" xmlns:a="a" xmlns:r="r")";
    write_bytes(f.dir / "talk.pptx",
                fixtures::zip_store({{"ppt/presentation.xml",
                                      fixtures::text("<p:presentation " + p +
                                                     R"(><p:sldIdLst><p:sldId id="256" r:id="rId1"/></p:sldIdLst></p:presentation>)")},
                                     {"ppt/_rels/presentation.xml.rels",
                                      fixtures::text(R"(<Relationships><Relationship Id="rId1" Target="slides/slide1.xml"/></Relationships>)")},
                                     {"ppt/slides/slide1.xml",
                                      fixtures::text("<p:sld " + p + "><p:sp><p:txBody><a:p><a:r><a:t>Hello slides</a:t>"
                                                                     "</a:r></a:p></p:txBody></p:sp></p:sld>")}}));
    write_bytes(f.dir / "costs.xlsx",
                fixtures::zip_store({{"xl/workbook.xml",
                                      fixtures::text(R"(<workbook><sheets><sheet name="Costs" r:id="a"/></sheets></workbook>)")},
                                     {"xl/_rels/workbook.xml.rels",
                                      fixtures::text(R"(<Relationships><Relationship Id="a" Target="worksheets/sheet1.xml"/></Relationships>)")},
                                     {"xl/worksheets/sheet1.xml",
                                      fixtures::text(R"(<worksheet><sheetData><row r="1"><c r="A1" t="inlineStr"><is><t>Tea</t></is></c>)"
                                                     R"(<c r="B1"><v>3</v></c></row></sheetData></worksheet>)")}}));
    f.start();
    f.on();
    f.select("talk.pptx");
    REQUIRE(wait_for([&] { return f.pane().shows_document(); }));
    CHECK(f.pane().markdown_text().contains(QStringLiteral("Hello slides")));
    QToolButton* edit = f.pane().button(QStringLiteral("preview-edit"));
    f.pane().button(QStringLiteral("preview-markdown"))->click();
    CHECK(f.pane().text() == QStringLiteral("Slide 1\nHello slides\n"));  // the plain text
    CHECK(edit->toolTip() == QStringLiteral("A PowerPoint presentation can't be edited here."));
    f.pane().button(QStringLiteral("preview-markdown"))->click();
    f.select("costs.xlsx");
    REQUIRE(wait_for([&] { return f.pane().shows_document() && f.pane().markdown_text().startsWith(QStringLiteral("Costs")); }));
    CHECK(f.pane().markdown_text().contains(QStringLiteral("Tea")));
    f.pane().button(QStringLiteral("preview-markdown"))->click();
    CHECK(f.pane().text() == QStringLiteral("Costs\nTea\t3\n"));
    f.pane().button(QStringLiteral("preview-markdown"))->click();
}

// Asked for 2026-12-22: Pages and Numbers files (iwork_test.cpp has the formats themselves).
TEST_CASE("Pages and Numbers documents show their text, their pages or their picture", "[ui][qt][preview][iwork]") {
    Fixture f;
    const std::string sf = R"(xmlns:sf="sf" xmlns:sl="sl" xmlns:ls="ls")";
    write_bytes(f.dir / "letter.pages",
                fixtures::zip_store({{"index.xml", fixtures::text("<sl:document " + sf +
                                                                  "><sf:text-storage sf:kind=\"body\"><sf:text-body><sf:p>Dear reader"
                                                                  "</sf:p></sf:text-body></sf:text-storage></sl:document>")}}));
    write_bytes(f.dir / "laid-out.pages", fixtures::zip_store({{"QuickLook/Preview.pdf", fixtures::pdf(2, "Pages")}}));
    write_bytes(f.dir / "picture.pages", fixtures::zip_store({{"preview.jpg", fixtures::png(8, 6, 200, 10, 10)}}));
    write_bytes(f.dir / "costs.numbers",
                fixtures::zip_store({{"index.xml",
                                      fixtures::text("<ls:document " + sf +
                                                     "><ls:workspace ls:workspace-name=\"Costs\"><sf:tabular-model sf:name=\"Food\">"
                                                     "<sf:datasource><sf:t sf:ct=\"0\"><sf:ct sfa:s=\"Tea\"/></sf:t><sf:n sf:v=\"3\"/>"
                                                     "</sf:datasource></sf:tabular-model></ls:workspace></ls:document>")}}));
    write_bytes(f.dir / "secret.numbers", fixtures::zip_store({{".iwph", fixtures::text("x")}}));
    write_bytes(f.dir / "broken.pages", fixtures::text("not a zip"));
    f.start();
    f.on();

    f.select("letter.pages");
    REQUIRE(wait_for([&] { return f.pane().shows_document(); }));
    CHECK(f.pane().markdown_text().contains(QStringLiteral("Dear reader")));
    CHECK(f.pane().button(QStringLiteral("preview-edit"))->toolTip() == QStringLiteral("A Pages document can't be edited here."));

    f.select("costs.numbers");
    REQUIRE(wait_for([&] { return f.pane().shows_document() && f.pane().markdown_text().startsWith(QStringLiteral("Costs")); }));
    CHECK(f.pane().button(QStringLiteral("preview-edit"))->toolTip() ==
          QStringLiteral("A Numbers spreadsheet can't be edited here."));
    f.pane().button(QStringLiteral("preview-markdown"))->click();
    CHECK(f.pane().text() == QStringLiteral("Costs\nFood\nTea\t3\n"));
    f.pane().button(QStringLiteral("preview-markdown"))->click();

    f.select("laid-out.pages");
    REQUIRE(wait_for([&] { return f.pane().pdf_pages() == 2; }));

    f.select("picture.pages");
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Image; }));

    f.select("secret.numbers");
    REQUIRE(wait_for([&] { return f.pane().message().contains(QStringLiteral("protected with a password")); }));

    f.select("broken.pages");
    REQUIRE(wait_for([&] { return f.pane().message().contains(QStringLiteral("not an iWork document")); }));
}

TEST_CASE("a Markdown file shows rendered, with a button to its text that is kept for the next one",
          "[ui][qt][preview]") {
    Fixture f;
    write(f.dir / "a.md", "# Title\n\nSome **bold** text and a [link](https://example.com).\n\n- one\n- two\n");
    write(f.dir / "b.markdown", "## Second\n");
    write(f.dir / "c.txt", "# not markdown\n");
    write_bytes(f.dir / "pic.png", fixtures::png(8, 8, 200, 10, 10));
    f.start();
    f.on();

    f.select("a.md");
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Markdown; }));
    QToolButton* toggle = f.pane().button(QStringLiteral("preview-markdown"));
    REQUIRE(toggle != nullptr);
    CHECK(toggle->isVisibleTo(&f.pane()));
    CHECK(toggle->isChecked());
    CHECK(toggle->toolTip() == QStringLiteral("Show as text"));
    const QString shown = f.pane().markdown_text();
    CHECK(shown.contains(QStringLiteral("Title")));
    CHECK_FALSE(shown.contains(QStringLiteral("# Title")));  // rendered: no marks
    CHECK_FALSE(shown.contains(QStringLiteral("**")));
    CHECK(f.pane().text().startsWith(QStringLiteral("# Title")));  // the file's text is still there
    // the text's tools are for the text
    CHECK_FALSE(f.pane().button(QStringLiteral("preview-wrap"))->isVisibleTo(&f.pane()));
    CHECK_FALSE(f.pane().button(QStringLiteral("preview-find"))->isVisibleTo(&f.pane()));
    // nothing is followed or loaded from the file's references
    QTextBrowser* view = f.pane().markdown_view();
    CHECK_FALSE(view->openLinks());
    CHECK_FALSE(view->openExternalLinks());
    // nothing is loaded: an empty picture, not the file's 8 x 8 one. Never a null answer (this test wanted one until
    // 2026-12-22): QTextDocument then opens the file itself
    const QVariant picture = view->loadResource(
        QTextDocument::ImageResource, QUrl::fromLocalFile(QString::fromStdString(fs_util::to_utf8(f.dir / "pic.png"))));
    REQUIRE_FALSE(picture.isNull());
    CHECK(picture.value<QImage>().size() == QSize(1, 1));

    // the zoom works on the rendered text and is the text's zoom
    f.pane().button(QStringLiteral("preview-zoom-in"))->click();
    CHECK(view->document()->defaultFont().pointSizeF() == Catch::Approx(pv::TEXT_POINTS * pv::ZOOM_STEP));

    toggle->click();  // to the text
    CHECK(f.pane().content() == PreviewPane::Content::Text);
    CHECK_FALSE(toggle->isChecked());
    CHECK(toggle->toolTip() == QStringLiteral("Show rendered"));
    CHECK(f.pane().button(QStringLiteral("preview-wrap"))->isVisibleTo(&f.pane()));
    CHECK(f.pane().text_point_size() == Catch::Approx(pv::TEXT_POINTS * pv::ZOOM_STEP));

    f.select("b.markdown");  // the choice is kept
    REQUIRE(wait_for([&] { return f.pane().text().startsWith(QStringLiteral("## Second")); }));
    CHECK(f.pane().content() == PreviewPane::Content::Text);
    CHECK(f.pane().shows_markdown());
    toggle->click();  // back to rendered
    CHECK(f.pane().content() == PreviewPane::Content::Markdown);
    CHECK(f.pane().markdown_text().trimmed() == QStringLiteral("Second"));

    f.select("c.txt");  // plain text: no button, never rendered
    REQUIRE(wait_for([&] { return f.pane().text().startsWith(QStringLiteral("# not")); }));
    CHECK(f.pane().content() == PreviewPane::Content::Text);
    CHECK_FALSE(toggle->isVisibleTo(&f.pane()));
    CHECK_FALSE(f.pane().shows_markdown());

    f.select("a.md");
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Markdown; }));
}

TEST_CASE("a PDF shows its pages fitted to the width, zooms, and gives its facts; a damaged one says so",
          "[ui][qt][preview]") {
    Fixture f;
    write_bytes(f.dir / "doc.pdf", fixtures::pdf(3, "Quarterly report"));
    write_bytes(f.dir / "broken.pdf", fixtures::text("%PDF-1.4\nnot really a pdf"));
    write(f.dir / "a.txt", "text");
    f.start();
    f.on();
    f.select("doc.pdf");
    REQUIRE(wait_for([&] { return f.pane().pdf_pages() == 3; }));
    CHECK(f.pane().content() == PreviewPane::Content::Pdf);
    CHECK(f.pane().info_summary() == QStringLiteral("3 pages"));
    bool titled = false;
    for (const auto& [label, value] : f.pane().info_rows()) {
        titled = titled || (label == QStringLiteral("Title") && value == QStringLiteral("Quarterly report"));
    }
    CHECK(titled);
    // fitted: the page fills the width, so nothing scrolls sideways; the pages run on below
    QCoreApplication::processEvents();
    CHECK(f.pane().h_bar()->maximum() == 0);
    CHECK(f.pane().v_bar()->maximum() > 0);
    const double fit = f.pane().zoom();
    f.pane().button(QStringLiteral("preview-zoom-in"))->click();
    CHECK(f.pane().zoom() == Catch::Approx(fit * pv::ZOOM_STEP));
    CHECK(f.pane().pdf_view()->zoomFactor() == Catch::Approx(fit * pv::ZOOM_STEP));
    f.pane().button(QStringLiteral("preview-fit"))->click();
    CHECK(f.pane().zoom() == Catch::Approx(fit));

    f.select("broken.pdf");
    REQUIRE(wait_for([&] { return f.pane().message() == QStringLiteral("Cannot show this PDF."); }));
    CHECK(f.pane().pdf_pages() == 0);

    f.select("doc.pdf");
    REQUIRE(wait_for([&] { return f.pane().pdf_pages() == 3; }));
    f.select("a.txt");  // another kind lets the document go
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Text; }));
    CHECK(f.pane().pdf_pages() == 0);
    CHECK(f.pane().info_summary().isEmpty());
}

TEST_CASE("a PDF of any size is shown: no size limit", "[ui][qt][preview]") {
    ui::PreviewWindow::set_free_memory_for_tests(4ull << 30);  // whatever else runs on this machine
    // 260 MB, past the 256 MB the preview once read at most ("Too large to preview."); the padding is a hole in the
    // file (a comment of zero bytes), so the disk isn't filled
    Fixture f;
    constexpr std::uint64_t padding = 260ull << 20;
    const auto parts = fixtures::pdf_padded(2, padding, "Big one");
    {
        std::ofstream out(f.dir / "big.pdf", std::ios::binary);
        out.write(reinterpret_cast<const char*>(parts.head.data()), static_cast<std::streamsize>(parts.head.size()));
        out.seekp(static_cast<std::streamoff>(parts.head.size() + padding));
        out.write(reinterpret_cast<const char*>(parts.tail.data()), static_cast<std::streamsize>(parts.tail.size()));
    }
    REQUIRE(fs::file_size(f.dir / "big.pdf") > (256ull << 20));
    f.start();
    f.on();
    f.select("big.pdf");
    REQUIRE(f.settled());  // the file is read
    REQUIRE(wait_for([&] { return f.pane().pdf_pages() == 2 || !f.pane().message().isEmpty(); }));
    INFO(f.pane().message().toStdString());
    CHECK(f.pane().pdf_pages() == 2);
    CHECK(f.pane().content() == PreviewPane::Content::Pdf);
}

TEST_CASE("an Outlook message previews as text: its header lines and body; a damaged one says so", "[ui][qt][preview]") {
    Fixture f;
    fixtures::MsgSpec m;
    m.subject = "Lunch";
    m.from_name = "Ann";
    m.from_address = "ann@example.com";
    m.to = "Bob";
    m.body = "See you at noon.";
    m.attachments = {{"menu.pdf", 100}};
    write_bytes(f.dir / "lunch.msg", fixtures::outlook_msg(m));
    write_bytes(f.dir / "broken.msg", fixtures::text("not a message"));
    f.start();
    f.on();
    f.select("lunch.msg");
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Text; }));
    const QString text = f.pane().text();
    CHECK(text.startsWith(QStringLiteral("From: Ann <ann@example.com>\nTo: Bob\nSubject: Lunch\n")));
    CHECK(text.contains(QStringLiteral("Attachments: menu.pdf (100 bytes)")));
    CHECK(text.endsWith(QStringLiteral("See you at noon.")));
    CHECK(f.pane().button(QStringLiteral("preview-wrap"))->isVisibleTo(&f.pane()));  // long lines can wrap

    f.select("broken.msg");
    REQUIRE(wait_for([&] { return f.pane().message().contains(QStringLiteral("Cannot read this Outlook message.")); }));
}

TEST_CASE("a compiled Java class shows as Java source, and raw when asked for", "[ui][qt][preview][java]") {
    Fixture f;
    write_bytes(f.dir / "Pair.class", test_data("java/Pair.class"));
    write(f.dir / "Broken.class", std::string("\xca\xfe\xba\xbe\0\0\0\x34\0\x10", 10));
    f.start();
    f.on();
    f.select("Pair.class");
    REQUIRE(wait_for([&] { return f.pane().text().contains(QStringLiteral("public record Pair(String left, int right)")); }));
    CHECK(f.pane().content() == PreviewPane::Content::Text);

    QAction* raw = view_action(f.pane(), preview::ViewAs::Raw);
    REQUIRE(raw != nullptr);
    raw->trigger();
    REQUIRE(wait_for([&] { return f.pane().text().startsWith(QStringLiteral("00000000  ca fe ba be")); }));
    QAction* java = view_action(f.pane(), preview::ViewAs::Java);
    REQUIRE(java != nullptr);
    java->trigger();
    REQUIRE(wait_for([&] { return f.pane().text().contains(QStringLiteral("public record Pair")); }));

    // a damaged one says why, and can still be looked at
    f.select("Broken.class");
    REQUIRE(f.settled());
    REQUIRE(f.pane().content() == PreviewPane::Content::Message);
    CHECK(button(f.pane(), "preview-as-raw")->isVisible());
}

TEST_CASE("a certificate written as bare Base64 and a UTF-16 web page have a preview", "[ui][qt][preview]") {
    Fixture f;
    write_bytes(f.dir / "server.cer", test_data("x509/bare-base64.cer"));
    write(f.dir / "page.aspx", std::string("\xff\xfe<\0p\0>\0h\0i\0", 12));
    f.start();
    f.on();
    f.select("server.cer");
    REQUIRE(wait_for([&] { return f.pane().markdown_text().contains(QStringLiteral("test.example")); }));
    f.select("page.aspx");
    REQUIRE(wait_for([&] { return f.pane().text() == QStringLiteral("<p>hi"); }));
}

TEST_CASE("a PDF or Outlook message that doesn't fit in the free memory says so", "[ui][qt][preview][hang]") {
    Fixture f;
    write_bytes(f.dir / "a.pdf", fixtures::pdf(1));
    write(f.dir / "b.msg", std::string(5000, 'x'));
    f.start();
    f.on();
    ui::PreviewWindow::set_free_memory_for_tests(300);
    for (const char* name : {"a.pdf", "b.msg"}) {
        INFO(name);
        f.select(name);
        CHECK(wait_for([&] { return f.pane().message().startsWith(QString::fromLatin1(name)) &&
                                    f.pane().message().contains(QStringLiteral("too big to preview with the memory")); }));
    }
    ui::PreviewWindow::set_free_memory_for_tests(4ull << 30);
    f.select("a.pdf");  // the positive control
    CHECK(wait_for([&] { return f.pane().pdf_pages() == 1; }));
}

TEST_CASE("a big Markdown file is rendered once, its start only", "[ui][qt][preview][markdown][hang]") {
    Fixture f;
    const WholeTextLimits limits(100 * 1024, 0);
    ui::PreviewWindow::hold_pieces_for_tests(true);
    std::string md;
    for (int i = 0; md.size() < 700 * 1024; ++i) {
        md += "## Head " + std::to_string(i) + "\n\nSome *text* in a paragraph.\n\n";
    }
    write(f.dir / "big.md", md);
    f.start();
    f.on();
    f.select("big.md");
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Markdown; }));
    const QPointer<QTextDocument> rendered = f.pane().markdown_view()->document();
    CHECK(f.pane().markdown_text().startsWith(QStringLiteral("Head 0")));
    CHECK(f.pane().markdown_text().endsWith(QStringLiteral("show it as text to read all of it)")));
    ui::PreviewWindow::hold_pieces_for_tests(false);
    f.preview().resume_pieces_for_tests();
    REQUIRE(wait_for([&] { return f.pane().text() == QString::fromStdString(md); }, 20000));  // the text has it all
    CHECK(rendered == f.pane().markdown_view()->document());  // not rendered again for each piece
}
