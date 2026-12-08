// Steps of spec/features/ui/preview_documents_and_tools.feature (C++ only, 2026-12-08): the log level box, the rotate
// buttons, Office files, archives and certificates in the preview, the Tools menu's Base64 tool, Tab from the preview.
#include <QApplication>
#include <QComboBox>
#include <QMenu>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>
#include <QtTest/QTest>
#include <filesystem>
#include <fstream>
#include <functional>

#include "../../fixtures/fixtures.h"
#include "ui/base64_window.h"
#include "ui/explorer_side.h"
#include "ui/folder_tree.h"
#include "ui/main_window.h"
#include "ui/preview_window.h"
#include "ui/qt_text.h"
#include "ui_common.h"

namespace {

namespace fs = std::filesystem;
namespace fixtures = fileem::fixtures;
using fileem::bdd::Driver;
using fileem::bdd::StepArgs;
using fileem::bdd::World;
using fileem::ui::PreviewPane;
using namespace fileem::bdd::ui_steps;

PreviewPane& pane(World& w) {
    return w.app().main_window().preview().pane();
}

void wait_loaded(World& w) {
    auto& p = w.app().main_window().preview();
    expect(w.app().wait_until([&] { return !p.settling() && !p.loading(); }), "the preview kept loading");
}

void write_bytes(const fs::path& p, const fixtures::Bytes& bytes) {
    fs::create_directories(p.parent_path());
    std::ofstream out(p, std::ios::binary);
    out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
}

// ---- the level box and the rotate buttons ----

const fileem::bdd::Step pick_level("I pick {string} in the preview's level box", [](World& w, const StepArgs& a) {
    wait_loaded(w);
    QComboBox* box = pane(w).log_level_box();
    expect(w.app().wait_until([&] { return box->isVisible(); }), "the preview has no level box");
    const int i = box->findText(fileem::ui::qstr(a.str(0)));
    expect(i >= 0, "the level box has no \"" + a.str(0) + "\"");
    box->setCurrentIndex(i);  // as picking it from the list does
    w.app().wait_idle();
});

const fileem::bdd::Step no_rotate("the preview has no rotate buttons", [](World& w, const StepArgs&) {
    wait_loaded(w);
    for (const char* id : {"preview-rotate-left", "preview-rotate-right", "preview-save"}) {
        expect(!pane(w).button(QString::fromLatin1(id))->isVisible(), std::string(id) + " shows");
    }
});

const fileem::bdd::Step has_rotate("the preview has its rotate buttons", [](World& w, const StepArgs&) {
    const bool ok = w.app().wait_until([&] {
        return pane(w).content() == PreviewPane::Content::Image &&
               pane(w).button(QStringLiteral("preview-rotate-left"))->isVisible() &&
               pane(w).button(QStringLiteral("preview-rotate-right"))->isVisible();
    });
    expect(ok, "the picture's rotate buttons don't show");
});

// ---- Office files, archives, certificates ----

const fileem::bdd::Step pptx_file("a PowerPoint file {string} with a slide saying {string}", [](World& w,
                                                                                             const StepArgs& a) {
    const std::string ns = R"(xmlns:p="p" xmlns:a="a" xmlns:r="r")";
    write_bytes(w.path(a.str(0)),
                fixtures::zip_store(
                    {{"ppt/presentation.xml",
                      fixtures::text("<p:presentation " + ns +
                                     R"(><p:sldIdLst><p:sldId id="256" r:id="rId1"/></p:sldIdLst></p:presentation>)")},
                     {"ppt/_rels/presentation.xml.rels",
                      fixtures::text(R"(<Relationships><Relationship Id="rId1" Target="slides/slide1.xml"/></Relationships>)")},
                     {"ppt/slides/slide1.xml", fixtures::text("<p:sld " + ns + "><p:sp><p:txBody><a:p><a:r><a:t>" +
                                                              a.str(1) + "</a:t></a:r></a:p></p:txBody></p:sp></p:sld>")}}));
});

const fileem::bdd::Step xlsx_file("an Excel file {string} with {string} in A1 and {string} in B1", [](World& w,
                                                                                                   const StepArgs& a) {
    write_bytes(w.path(a.str(0)),
                fixtures::zip_store(
                    {{"xl/workbook.xml",
                      fixtures::text(R"(<workbook><sheets><sheet name="Costs" r:id="a"/></sheets></workbook>)")},
                     {"xl/_rels/workbook.xml.rels",
                      fixtures::text(R"(<Relationships><Relationship Id="a" Target="worksheets/sheet1.xml"/></Relationships>)")},
                     {"xl/worksheets/sheet1.xml",
                      fixtures::text(R"(<worksheet><sheetData><row r="1"><c r="A1" t="inlineStr"><is><t>)" + a.str(1) +
                                     R"(</t></is></c><c r="B1"><v>)" + a.str(2) + "</v></c></row></sheetData></worksheet>")}}));
});

const fileem::bdd::Step zip_holding("a ZIP archive {string} holding {string}", [](World& w, const StepArgs& a) {
    std::vector<std::pair<std::string, fixtures::Bytes>> entries;
    for (const std::string& name : split_names(a.str(1))) {
        entries.emplace_back(name, fixtures::text("x"));
    }
    write_bytes(w.path(a.str(0)), fixtures::zip_store(entries));
});

const fileem::bdd::Step test_certificate("the test certificate {string} saved as {string}", [](World& w,
                                                                                              const StepArgs& a) {
    fs::copy_file(fs::path(FILEEM_TEST_DATA) / "x509" / a.str(0), w.path(a.str(1)));
});

const fileem::bdd::Step rich_contains("the preview's rich text contains {string}", [](World& w, const StepArgs& a) {
    const QString want = fileem::ui::qstr(a.str(0));
    const bool ok = w.app().wait_until([&] { return pane(w).shows_document() && pane(w).markdown_text().contains(want); });
    expect(ok, "the rich text is:\n" + fileem::ui::utf8(pane(w).markdown_text()));
});

const fileem::bdd::Step click_rendered("I click the preview's rendered and text button", [](World& w, const StepArgs&) {
    QToolButton* b = pane(w).button(QStringLiteral("preview-markdown"));
    expect(b->isVisible() && b->isEnabled(), "the rendered and text button doesn't show");
    QTest::mouseClick(b, Qt::LeftButton);
    w.app().wait_idle();
});

const fileem::bdd::Step text_starts("the preview's text starts with:", [](World& w, const StepArgs& a) {
    expect(a.doc_string != nullptr, "the step needs the text below it");
    const QString want = fileem::ui::qstr(*a.doc_string);
    const bool ok = w.app().wait_until([&] { return pane(w).text().startsWith(want); });
    expect(ok, "the preview shows:\n" + fileem::ui::utf8(pane(w).text()));
});

// ---- the Tools menu and Base64 ----

fileem::ui::Base64Window& base64(World& w) {
    fileem::ui::Base64Window* tool = w.app().main_window().base64_window();
    expect(tool != nullptr && tool->isVisible(), "the Base64 window isn't open");
    return *tool;
}

// as a user does it: a click on the toolbar button opens its menu, a click on the item
const fileem::bdd::Step choose_tool("I choose {string} from the Tools menu", [](World& w, const StepArgs& a) {
    Driver& d = w.app();
    fileem::ui::MainWindow& main = d.main_window();
    auto* b = qobject_cast<QToolButton*>(main.toolbar()->widgetForAction(main.toolbar_action(QStringLiteral("tools"))));
    expect(b != nullptr && b->isVisible(), "the toolbar has no Tools button");
    const QString item = fileem::ui::qstr(a.str(0));
    bool found = false;
    int tries = 0;
    std::function<void()> pick = [&] {
        auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
        if (menu == nullptr) {
            if (++tries < 200) {
                QTimer::singleShot(10, pick);
            }
            return;
        }
        for (QAction* action : menu->actions()) {
            if (action->text() == item) {
                found = true;
                QTest::mouseClick(menu, Qt::LeftButton, Qt::NoModifier, menu->actionGeometry(action).center());
                return;
            }
        }
        menu->close();
    };
    QTimer::singleShot(10, pick);
    QTest::mouseClick(b, Qt::LeftButton);
    d.wait_idle();
    expect(found, "the Tools menu has no \"" + a.str(0) + "\"");
    expect(d.wait_until([&] { return main.base64_window() != nullptr && main.base64_window()->isVisible(); }),
           "no Base64 window opened");
});

const fileem::bdd::Step base64_type("I type {string} into the Base64 input", [](World& w, const StepArgs& a) {
    QPlainTextEdit* in = base64(w).input();
    in->clear();
    in->setFocus(Qt::OtherFocusReason);
    in->insertPlainText(fileem::ui::qstr(a.str(0)));  // QTest types ASCII only ("héllo")
    w.app().wait_idle();
});

const fileem::bdd::Step base64_click("I click {string} in the Base64 window", [](World& w, const StepArgs& a) {
    const QString want = fileem::ui::qstr(a.str(0));
    for (QPushButton* b : base64(w).findChildren<QPushButton*>()) {
        if (QString(b->text()).remove(QLatin1Char('&')) == want) {
            QTest::mouseClick(b, Qt::LeftButton);
            w.app().wait_idle();
            return;
        }
    }
    expect(false, "the Base64 window has no \"" + a.str(0) + "\" button");
});

const fileem::bdd::Step base64_result("the Base64 result is {string}", [](World& w, const StepArgs& a) {
    const std::string got = fileem::ui::utf8(base64(w).output()->toPlainText());
    expect(got == a.str(0), "the result is \"" + got + "\"");
});

const fileem::bdd::Step base64_says("the Base64 window says {string}", [](World& w, const StepArgs& a) {
    const std::string got = fileem::ui::utf8(base64(w).status());
    expect(got == a.str(0), "it says \"" + got + "\"");
});

// ---- Tab ----

QPlainTextEdit& preview_text(World& w) {
    auto* t = pane(w).findChild<QPlainTextEdit*>(QStringLiteral("preview-text"));
    expect(t != nullptr, "no text in the preview");
    return *t;
}

const fileem::bdd::Step click_text("I click into the preview's text", [](World& w, const StepArgs&) {
    wait_loaded(w);
    QPlainTextEdit& t = preview_text(w);
    t.window()->activateWindow();
    QTest::mouseClick(t.viewport(), Qt::LeftButton, Qt::NoModifier, QPoint(5, 5));
    expect(w.app().wait_until([&] { return t.hasFocus(); }), "the click didn't give the preview's text the focus");
});

const fileem::bdd::Step tree_focus("the folder tree has the keyboard focus", [](World& w, const StepArgs&) {
    Driver& d = w.app();
    QWidget* tree = &d.main_window().left().tree();
    expect(d.wait_until([&] { return QApplication::focusWidget() == tree; }), "the folder tree doesn't have the focus");
});

const fileem::bdd::Step text_focus("the preview's text has the keyboard focus", [](World& w, const StepArgs&) {
    QPlainTextEdit& t = preview_text(w);
    expect(w.app().wait_until([&] { return t.hasFocus(); }), "the preview's text lost the focus");
});

}  // namespace
