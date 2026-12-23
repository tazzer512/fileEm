// The preview's editing, checking and formatting text, inside a real main window (preview_fixture.h).
#include <QApplication>
#include <QCoreApplication>
#include <QDialog>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QTest>
#include <QTextBlock>
#include <QTextCursor>
#include <QToolButton>
#include <catch2/catch_test_macros.hpp>
#include <cstdio>

#include "core/model3mf.h"
#include "core/preview_lines.h"
#include "core/preview_text.h"
#include "core/preview_zoom.h"
#include "preview_fixture.h"
#include "ui/dialogs.h"
#include "ui/mdi.h"
#include "ui/preview_window.h"
#include "ui/themes.h"

#include <unistd.h>

using namespace fileem;
using fileem::testing::TempDir;
using ui::PreviewPane;
using namespace fileem::preview_tests;
namespace fs = std::filesystem;
namespace pv = fileem::preview_view;

// Asked for 2026-12-02: a quick edit of a text file, saved in its own encoding and line ends.
TEST_CASE("a text file can be edited in the preview and saved in one step, keeping its line ends",
          "[ui][qt][preview][edit]") {
    Fixture f;
    write(f.dir / "a.txt", "one\r\ntwo\r\n");
    write(f.dir / "other.txt", "other");
    f.start();
    f.on();
    f.select("a.txt");
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Text; }));
    QToolButton* edit = f.pane().button(QStringLiteral("preview-edit"));
    QToolButton* save = f.pane().button(QStringLiteral("preview-text-save"));
    REQUIRE(edit->isVisibleTo(&f.pane()));
    REQUIRE(edit->isEnabled());
    CHECK_FALSE(save->isVisibleTo(&f.pane()));
    edit->click();
    REQUIRE(f.pane().editing());
    auto* text = f.pane().findChild<QPlainTextEdit*>(QStringLiteral("preview-text"));
    CHECK_FALSE(text->isReadOnly());
    CHECK_FALSE(save->isEnabled());  // nothing changed yet
    QTextCursor c = text->textCursor();
    c.movePosition(QTextCursor::End);
    text->setTextCursor(c);
    QTest::keyClicks(text, QStringLiteral("three"));
    CHECK(f.pane().has_unsaved_edits());
    CHECK(save->isEnabled());

    // the selection moves on: asked whether to drop the changes (once); Cancel keeps the edited file shown
    f.select("other.txt");
    REQUIRE(answer_dialog("dialog-cancel"));
    QTest::qWait(pv::SETTLE_MS * 3);
    CHECK(QApplication::activeModalWidget() == nullptr);  // not asked again for the same move
    CHECK(f.pane().editing());
    CHECK(f.pane().text().endsWith(QStringLiteral("three")));

    // Ctrl+S saves: the file keeps its \r\n, editing ends, and the preview follows the selection again
    QTest::keyClick(text, Qt::Key_S, Qt::ControlModifier);
    REQUIRE(wait_for([&] { return !f.pane().editing(); }));
    CHECK(read_all(f.dir / "a.txt") == "one\r\ntwo\r\nthree");
    REQUIRE(wait_for([&] { return f.pane().text() == QStringLiteral("other"); }));
    for (const auto& entry : fs::directory_iterator(f.dir)) {
        CHECK(entry.path().filename().string().find(".part") == std::string::npos);  // no temp file left
    }
}

// Asked for 2026-12-02: moving off an edited file asks; Discard shows what is selected now.
TEST_CASE("moving the selection off an edited file asks, and Discard follows the selection", "[ui][qt][preview][edit]") {
    Fixture f;
    write(f.dir / "a.txt", "mine\n");
    write(f.dir / "other.txt", "other");
    f.start();
    f.on();
    f.select("a.txt");
    REQUIRE(wait_for([&] { return f.pane().text() == QStringLiteral("mine\n"); }));
    f.pane().start_edit();
    auto* text = f.pane().findChild<QPlainTextEdit*>(QStringLiteral("preview-text"));
    QTest::keyClicks(text, QStringLiteral("x"));
    f.select("other.txt");
    REQUIRE(answer_dialog("dialog-ok"));
    REQUIRE(wait_for([&] { return f.pane().text() == QStringLiteral("other"); }));
    CHECK_FALSE(f.pane().editing());
    CHECK(read_all(f.dir / "a.txt") == "mine\n");
}

// Asked for 2026-12-02: editing while the line filter shows some lines; the save writes the whole file,
// the hidden lines as they were.
TEST_CASE("an edit made while lines are filtered saves the whole file", "[ui][qt][preview][edit][lines]") {
    Fixture f;
    write(f.dir / "a.log", "INFO start\r\nERROR one\r\nINFO middle\r\nERROR two\r\nINFO end\r\n");
    f.start();
    f.on();
    f.select("a.log");
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Text; }));
    f.pane().set_line_filter_open(true);
    f.pane().set_line_filter(QStringLiteral("error"));
    REQUIRE(f.pane().text() == QStringLiteral("ERROR one\nERROR two"));
    QToolButton* edit = f.pane().button(QStringLiteral("preview-edit"));
    REQUIRE(edit->isEnabled());
    edit->click();
    REQUIRE(f.pane().editing());
    auto* text = f.pane().findChild<QPlainTextEdit*>(QStringLiteral("preview-text"));
    const auto replace_all = [&](const QString& with) {  // as typing does (setPlainText clears "modified")
        QTextCursor c(text->document());
        c.select(QTextCursor::Document);
        c.insertText(with);
    };
    replace_all(QStringLiteral("ERROR one fixed\nERROR two"));
    CHECK(f.pane().has_unsaved_edits());
    CHECK(f.pane().edited_text() == QStringLiteral("INFO start\nERROR one fixed\nINFO middle\nERROR two\nINFO end\n"));

    // another filter while editing keeps the edit: it is made from the edited whole text
    f.pane().set_line_filter(QStringLiteral("middle"));
    CHECK(f.pane().text() == QStringLiteral("INFO middle"));
    CHECK(f.pane().has_unsaved_edits());
    replace_all(QStringLiteral("INFO middle!"));
    f.pane().set_line_filter(QString());  // every line again
    CHECK(f.pane().text() == QStringLiteral("INFO start\nERROR one fixed\nINFO middle!\nERROR two\nINFO end\n"));
    f.pane().set_line_filter(QStringLiteral("error"));

    QTest::keyClick(text, Qt::Key_S, Qt::ControlModifier);
    REQUIRE(wait_for([&] { return !f.pane().editing(); }));
    // the whole file, its \r\n kept, whatever the filter showed
    CHECK(read_all(f.dir / "a.log") == "INFO start\r\nERROR one fixed\r\nINFO middle!\r\nERROR two\r\nINFO end\r\n");
    CHECK(f.pane().text() == QStringLiteral("ERROR one fixed\nERROR two"));  // still filtered
}

// Asked for 2026-12-07: the text being edited has a red border (the theme's danger colour), not the blue
// focus border.
TEST_CASE("the text being edited has a red border", "[ui][qt][preview][edit]") {
    Fixture f;
    write(f.dir / "a.txt", "one\ntwo\n");
    f.start();
    f.on();
    f.select("a.txt");
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Text; }));
    auto* text = f.pane().findChild<QPlainTextEdit*>(QStringLiteral("preview-text"));
    REQUIRE(text != nullptr);
    const auto border = [&] {
        QCoreApplication::processEvents();
        const QImage image = text->grab().toImage();
        return image.pixelColor(0, image.height() / 2).rgb();
    };
    // Classic (no theme sheet): app.qss's red; a theme: its own @danger, in light and dark
    struct Look {
        theme::Family family;
        bool dark;
        QColor red;
    };
    const std::vector<Look> looks{
        {theme::Family::Classic, false, QColor(QStringLiteral("#e01b24"))},
        {theme::Family::MacOs, true,
         QColor(QString::fromStdString(ui::themes::colors(theme::Family::MacOs, true).at("danger")))},
        {theme::Family::Adwaita, false,
         QColor(QString::fromStdString(ui::themes::colors(theme::Family::Adwaita, false).at("danger")))},
    };
    for (const Look& look : looks) {
        CAPTURE(std::string(theme::id(look.family)), look.dark);
        ui::themes::apply(look.family, look.dark);
        const QRgb before = border();
        const int frame_before = text->frameWidth();
        CHECK(before != look.red.rgb());

        f.pane().button(QStringLiteral("preview-edit"))->click();
        REQUIRE(f.pane().editing());
        text->window()->activateWindow();  // a theme switch may take the activation (offscreen)
        text->setFocus(Qt::OtherFocusReason);
        QCoreApplication::processEvents();
        CHECK(text->hasFocus());
        CHECK(border() == look.red.rgb());  // focused: red, not the theme's focus colour
        f.pane().set_line_filter_open(true);  // the focus goes to the filter field: still red
        CHECK(border() == look.red.rgb());
        f.pane().set_line_filter_open(false);

        f.pane().button(QStringLiteral("preview-edit-cancel"))->click();  // no changes: no question
        REQUIRE_FALSE(f.pane().editing());
        CHECK(border() == before);
        CHECK(text->frameWidth() == frame_before);  // no frame left behind (Classic gets one only while editing)
    }
    ui::themes::apply(theme::Family::Classic, false);  // the next tests start from the default
}

TEST_CASE("a quick edit never overwrites a file changed meanwhile, and cancelling puts the text back",
          "[ui][qt][preview][edit]") {
    Fixture f;
    write(f.dir / "a.txt", "original\n");
    f.start();
    f.on();
    f.select("a.txt");
    REQUIRE(wait_for([&] { return f.pane().text() == QStringLiteral("original\n"); }));
    f.pane().start_edit();
    auto* text = f.pane().findChild<QPlainTextEdit*>(QStringLiteral("preview-text"));
    QTest::keyClicks(text, QStringLiteral("mine "));
    write(f.dir / "a.txt", "someone else's\n");  // changed on disk while editing
    f.pane().button(QStringLiteral("preview-text-save"))->click();
    REQUIRE(wait_for([] { return QApplication::activeModalWidget() != nullptr; }));
    auto* message = QApplication::activeModalWidget()->findChild<QLabel*>(QStringLiteral("dialog-message"));
    if (message != nullptr) {
        CHECK(message->text().contains(QStringLiteral("changed since it was opened")));
    }
    qobject_cast<QDialog*>(QApplication::activeModalWidget())->reject();
    REQUIRE(wait_for([] { return QApplication::activeModalWidget() == nullptr; }));
    CHECK(read_all(f.dir / "a.txt") == "someone else's\n");  // theirs is kept
    CHECK(f.pane().editing());                               // and so is the edit
    CHECK(f.pane().has_unsaved_edits());

    // Escape in the editor asks like Cancel; it never closes the preview, and "Cancel" keeps the edit
    QTest::keyClick(text, Qt::Key_Escape);
    REQUIRE(answer_dialog("dialog-cancel"));
    CHECK(f.preview().enabled());
    CHECK(f.pane().has_unsaved_edits());

    // Cancel asks; "Cancel" keeps the edit, "Discard" puts the file's text back
    f.pane().button(QStringLiteral("preview-edit-cancel"))->click();
    REQUIRE(answer_dialog("dialog-cancel"));
    CHECK(f.pane().editing());
    f.pane().button(QStringLiteral("preview-edit-cancel"))->click();
    REQUIRE(answer_dialog("dialog-ok"));
    CHECK_FALSE(f.pane().editing());
    CHECK(f.pane().text() == QStringLiteral("original\n"));
    CHECK(text->isReadOnly());
}

TEST_CASE("switching the preview off or quitting asks before an unsaved edit is dropped", "[ui][qt][preview][edit]") {
    Fixture f;
    write(f.dir / "a.txt", "text\n");
    f.start();
    f.on();
    f.select("a.txt");
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Text; }));
    f.pane().start_edit();
    QTest::keyClicks(f.pane().findChild<QPlainTextEdit*>(QStringLiteral("preview-text")), QStringLiteral("x"));

    f.preview().set_enabled(false);
    REQUIRE(answer_dialog("dialog-cancel"));
    CHECK(f.preview().enabled());
    CHECK(f.pane().has_unsaved_edits());

    f.window->close();
    REQUIRE(answer_dialog("dialog-cancel"));
    CHECK(f.window->isVisible());
    CHECK(f.pane().has_unsaved_edits());

    f.preview().set_enabled(false);
    REQUIRE(answer_dialog("dialog-ok"));
    CHECK_FALSE(f.preview().enabled());
    CHECK(read_all(f.dir / "a.txt") == "text\n");  // nothing was saved
}

TEST_CASE("only whole text files with one kind of line end can be edited; Latin-1 stays Latin-1",
          "[ui][qt][preview][edit]") {
    Fixture f;
    // big.txt is longer than the whole file's limit: never all of it is read (Fixture resets the limit)
    ui::PreviewWindow::set_whole_text_limits_for_tests(0, preview::MAX_TEXT_BYTES + 5);
    write(f.dir / "mixed.txt", "a\r\nb\n");
    write(f.dir / "big.txt", std::string(preview::MAX_TEXT_BYTES + 10, 'x'));
    write(f.dir / "latin.txt", "caf\xE9\n");
    write(f.dir / "nbsp.txt", "a\xC2\xA0" "b\n");
    f.start();
    f.on();
    QToolButton* edit = f.pane().button(QStringLiteral("preview-edit"));

    f.select("mixed.txt");
    REQUIRE(wait_for([&] { return f.pane().text().startsWith(QStringLiteral("a")); }));
    CHECK_FALSE(edit->isEnabled());
    CHECK(edit->toolTip().contains(QStringLiteral("different ways")));

    f.select("big.txt");
    const QString cut = QString::fromStdString(pv::truncated_note(preview::MAX_TEXT_BYTES + 5));
    REQUIRE(wait_for([&] { return f.pane().text().startsWith(QStringLiteral("xxx")) && f.pane().text().endsWith(cut); }));
    CHECK_FALSE(edit->isEnabled());

    f.select("latin.txt");
    REQUIRE(wait_for([&] { return f.pane().text() == QStringLiteral("café\n"); }));
    REQUIRE(edit->isEnabled());
    edit->click();
    auto* text = f.pane().findChild<QPlainTextEdit*>(QStringLiteral("preview-text"));
    text->moveCursor(QTextCursor::Start);
    text->insertPlainText(QStringLiteral("\u00E0 "));  // QTest types ASCII only
    f.pane().button(QStringLiteral("preview-text-save"))->click();
    REQUIRE(wait_for([&] { return !f.pane().editing(); }));
    CHECK(read_all(f.dir / "latin.txt") == "\xE0 caf\xE9\n");

    // a non-breaking space in a line nobody touched stays one
    f.select("nbsp.txt");
    REQUIRE(wait_for([&] { return f.pane().text().startsWith(QStringLiteral("a")); }));
    edit->click();
    text->moveCursor(QTextCursor::End);
    QTest::keyClicks(text, QStringLiteral("c"));
    f.pane().button(QStringLiteral("preview-text-save"))->click();
    REQUIRE(wait_for([&] { return !f.pane().editing(); }));
    CHECK(read_all(f.dir / "nbsp.txt") == "a\xC2\xA0" "b\nc");
}

// Asked for 2026-12-07: JSON, XML, YAML and .properties are checked as they show and while they are
// edited; the check bar names the first problem, links to it and marks its line.
TEST_CASE("JSON, XML, YAML and properties files are checked, live while editing", "[ui][qt][preview][check]") {
    Fixture f;
    write(f.dir / "good.json", "{\"a\": 1}\n");
    write(f.dir / "bad.json", "{\n  \"a\": 1,\n}\n");
    write(f.dir / "bad.yaml", "a: 1\n b: 2\n");
    write(f.dir / "dup.properties", "a=1\na=2\n");
    write(f.dir / "good.xml", "<a><b/></a>\n");
    write(f.dir / "notes.txt", "{ not checked\n");
    f.start();
    f.on();
    const auto show = [&](const char* name) {  // waits for that file's own text and its check
        const QString content = QString::fromStdString(read_all(f.dir / name));
        f.select(name);
        REQUIRE(wait_for([&] { return f.pane().text() == content && f.pane().checked(); }));
    };
    show("good.json");
    CHECK(f.pane().check_text() == QStringLiteral("✓ Valid JSON"));
    CHECK(f.pane().button(QStringLiteral("preview-format"))->isVisibleTo(&f.pane()));
    show("good.xml");
    CHECK(f.pane().check_text() == QStringLiteral("✓ Valid XML"));
    show("bad.yaml");
    CHECK(f.pane().check_text().startsWith(QStringLiteral("Line 2, column ")));
    show("dup.properties");
    CHECK(f.pane().check_text() ==
          QStringLiteral("Line 2, column 1: The key \"a\" is given twice (first on line 1); the later value wins"));

    show("bad.json");
    CHECK(f.pane().check_text() == QStringLiteral("Line 2, column 9: A comma before '}' is not allowed"));
    auto* text = f.pane().findChild<QPlainTextEdit*>(QStringLiteral("preview-text"));
    // its line is marked, and the link puts the cursor on the problem
    const auto marked_line = [&] {
        for (const QTextEdit::ExtraSelection& s : text->extraSelections()) {
            if (s.format.property(QTextFormat::FullWidthSelection).toBool()) {
                return s.cursor.blockNumber() + 1;
            }
        }
        return 0;
    };
    CHECK(marked_line() == 2);
    f.pane().go_to_problem();
    CHECK(text->textCursor().blockNumber() == 1);
    CHECK(text->textCursor().positionInBlock() == 8);

    // live while editing: fixed, then broken again
    f.pane().button(QStringLiteral("preview-edit"))->click();
    REQUIRE(f.pane().editing());
    QTextCursor c(text->document()->findBlockByNumber(1));
    c.movePosition(QTextCursor::EndOfBlock);
    c.deletePreviousChar();  // the comma
    REQUIRE(wait_for([&] { return f.pane().checked() && f.pane().check_text() == QStringLiteral("✓ Valid JSON"); }));
    CHECK(marked_line() == 0);
    c.insertText(QStringLiteral(" x"));
    REQUIRE(wait_for([&] { return f.pane().checked() && f.pane().check_problem().has_value(); }));
    CHECK(f.pane().check_text().startsWith(QStringLiteral("Line 2, column 10: ")));
    f.pane().discard_edit();

    // a file that isn't one of them has neither the bar nor the button
    show("good.json");
    f.select("notes.txt");
    REQUIRE(wait_for([&] { return f.pane().text().startsWith(QStringLiteral("{ not")); }));
    CHECK(f.pane().check_text().isEmpty());
    CHECK_FALSE(f.pane().button(QStringLiteral("preview-format"))->isVisibleTo(&f.pane()));
}

// Asked for 2026-12-07: formatting for a look (the file stays), formatting saved to the file, and
// formatting the text being edited.
TEST_CASE("formatting shows a formatted view, saves the formatted file, or formats the edit",
          "[ui][qt][preview][check][edit]") {
    Fixture f;
    write(f.dir / "a.json", "{\"a\":[1,2],\"b\":{}}\r\n");
    write(f.dir / "bad.json", "[1,]\n");
    f.start();
    f.on();
    f.select("a.json");
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Text && f.pane().checked(); }));
    const auto act = [&](const char* id) {
        QAction* a = f.pane().format_menu()->findChild<QAction*>(QString::fromLatin1(id));
        REQUIRE(a != nullptr);
        REQUIRE(a->isEnabled());
        a->trigger();
    };
    const QString formatted = QStringLiteral("{\n  \"a\": [\n    1,\n    2\n  ],\n  \"b\": {}\n}\n");

    // the formatted view: the file stays as it was
    act("format-view");
    REQUIRE(wait_for([&] { return f.pane().formatted_view(); }));
    CHECK(f.pane().text() == formatted);
    CHECK(f.pane().check_text().endsWith(QStringLiteral("Formatted view: the file is unchanged")));
    CHECK(read_all(f.dir / "a.json") == "{\"a\":[1,2],\"b\":{}}\r\n");
    CHECK(f.pane().format_menu()->findChild<QAction*>(QStringLiteral("format-view"))->isChecked());
    act("format-view");  // again: the file's own text
    CHECK_FALSE(f.pane().formatted_view());
    CHECK(f.pane().text() == QStringLiteral("{\"a\":[1,2],\"b\":{}}\n"));

    // format and save: the file is formatted, its \r\n line ends kept
    act("format-save");
    REQUIRE(wait_for([&] { return read_all(f.dir / "a.json") != "{\"a\":[1,2],\"b\":{}}\r\n" && !f.pane().editing(); }));
    QString expected = formatted;
    expected.replace(QStringLiteral("\n"), QStringLiteral("\r\n"));
    CHECK(read_all(f.dir / "a.json") == expected.toStdString());
    CHECK(f.pane().text() == formatted);
    // formatted already
    act("format-view");
    REQUIRE(wait_for([&] { return f.pane().check_text().endsWith(QStringLiteral("Already formatted")); }));
    CHECK_FALSE(f.pane().formatted_view());

    // while editing: the edit is formatted, Ctrl+Z undoes it, nothing is saved until Save
    f.pane().button(QStringLiteral("preview-edit"))->click();
    REQUIRE(f.pane().editing());
    auto* text = f.pane().findChild<QPlainTextEdit*>(QStringLiteral("preview-text"));
    {
        QTextCursor c(text->document());
        c.select(QTextCursor::Document);
        c.insertText(QStringLiteral("[3,4]"));
    }
    CHECK(f.pane().format_menu()->findChild<QAction*>(QStringLiteral("format-save")) == nullptr);
    act("format-edit");
    REQUIRE(wait_for([&] { return f.pane().text() == QStringLiteral("[\n  3,\n  4\n]"); }));
    text->undo();
    CHECK(f.pane().text() == QStringLiteral("[3,4]"));
    CHECK(read_all(f.dir / "a.json") == expected.toStdString());
    f.pane().discard_edit();

    // a file that isn't valid is left as it is, with the reason
    f.select("bad.json");
    REQUIRE(wait_for([&] { return f.pane().text() == QStringLiteral("[1,]\n") && f.pane().checked(); }));
    act("format-save");
    REQUIRE(wait_for([&] { return f.pane().check_text().contains(QStringLiteral("Not formatted: ")); }));
    CHECK(f.pane().check_text().endsWith(QStringLiteral("Not formatted: A comma before ']' is not allowed")));
    CHECK_FALSE(f.pane().editing());
    CHECK(read_all(f.dir / "bad.json") == "[1,]\n");

    // not while the line filter hides lines
    f.pane().set_line_filter_open(true);
    f.pane().set_line_filter(QStringLiteral("1"));
    CHECK_FALSE(f.pane().button(QStringLiteral("preview-format"))->isEnabled());
}

// Asked for 2026-12-08: Tab goes round the tree and the files from the docked preview too; an edit keeps
// Tab for indenting, and a field being typed into keeps it.
TEST_CASE("Tab moves between the tree and the files from the docked preview, not while editing",
          "[ui][qt][preview][edit][dual]") {
    Fixture f;
    write(f.dir / "a.txt", "one\n");
    f.start();
    f.on();
    f.preview().set_docked(true);
    f.select("a.txt");
    REQUIRE(wait_for([&] { return f.pane().text() == QStringLiteral("one\n"); }));
    auto* text = f.pane().findChild<QPlainTextEdit*>(QStringLiteral("preview-text"));
    REQUIRE(text->window() == f.window.get());  // docked: in the main window
    f.window->activateWindow();
    REQUIRE(wait_for([&] { return QApplication::activeWindow() == f.window.get(); }));
    text->setFocus(Qt::OtherFocusReason);
    REQUIRE(wait_for([&] { return text->hasFocus(); }));
    f.key(Qt::Key_Tab, f.window.get());
    CHECK(QApplication::focusWidget() == &f.window->left().tree());  // round the stops: the tree comes next
    f.key(Qt::Key_Tab, f.window.get());
    CHECK(f.tab()->is_list_widget(QApplication::focusWidget()));
    text->setFocus(Qt::OtherFocusReason);
    REQUIRE(wait_for([&] { return text->hasFocus(); }));
    f.key(Qt::Key_Backtab, f.window.get(), Qt::ShiftModifier);
    CHECK(QApplication::focusWidget() == &f.window->left().tree());  // back from the files: the tree
    CHECK_FALSE(text->hasFocus());

    // editing: Tab indents and the focus stays
    f.pane().button(QStringLiteral("preview-edit"))->click();
    REQUIRE(f.pane().editing());
    text->setFocus(Qt::OtherFocusReason);
    REQUIRE(wait_for([&] { return text->hasFocus(); }));
    text->moveCursor(QTextCursor::Start);
    f.key(Qt::Key_Tab, f.window.get());
    CHECK(text->hasFocus());
    CHECK(text->toPlainText() == QStringLiteral("\tone\n"));
    f.pane().button(QStringLiteral("preview-edit-cancel"))->click();

    // the filter box is typed into: Tab is its own
    QLineEdit* filter = f.tab()->filter();
    REQUIRE(filter->isVisible());
    filter->setFocus(Qt::OtherFocusReason);
    REQUIRE(wait_for([&] { return filter->hasFocus(); }));
    f.key(Qt::Key_Tab, f.window.get());
    CHECK(QApplication::focusWidget() != &f.window->left().tree());
    f.preview().set_docked(false);
}

// Asked for 2026-12-07: while editing, Tab and Shift+Tab indent in the file's own way instead of moving
// the focus; outside an edit Tab still moves it.
TEST_CASE("Tab and Shift+Tab indent the edited text in the file's own indentation", "[ui][qt][preview][edit]") {
    Fixture f;
    write(f.dir / "a.txt", "one\n    two\nthree\n");  // indented by 4 spaces
    write(f.dir / "tabs.txt", "plain\nlines\n");    // nothing indented: a tab
    f.start();
    f.on();
    f.select("a.txt");
    REQUIRE(wait_for([&] { return f.pane().text() == QStringLiteral("one\n    two\nthree\n"); }));
    auto* text = f.pane().findChild<QPlainTextEdit*>(QStringLiteral("preview-text"));
    const auto key = [&](Qt::Key k, Qt::KeyboardModifiers mods = Qt::NoModifier) {
        QTest::keyClick(text->window()->windowHandle(), k, mods);  // through the window, like typing
        QCoreApplication::processEvents();
    };

    // not editing: Tab moves the focus and changes nothing
    text->setFocus(Qt::OtherFocusReason);
    text->window()->activateWindow();
    REQUIRE(wait_for([&] { return text->hasFocus(); }));
    key(Qt::Key_Tab);
    CHECK(f.pane().text() == QStringLiteral("one\n    two\nthree\n"));

    f.pane().button(QStringLiteral("preview-edit"))->click();
    REQUIRE(f.pane().editing());
    REQUIRE(wait_for([&] { return text->hasFocus(); }));
    // at the cursor: to the next stop of 4
    QTextCursor c(text->document());
    c.setPosition(1);  // "o|ne"
    text->setTextCursor(c);
    key(Qt::Key_Tab);
    CHECK(f.pane().text() == QStringLiteral("o   ne\n    two\nthree\n"));
    CHECK(text->hasFocus());
    text->undo();
    // the selected lines: each one step in, then out again; one undo step each
    c.setPosition(0);
    c.setPosition(text->document()->findBlockByNumber(2).position() + 2, QTextCursor::KeepAnchor);
    text->setTextCursor(c);
    key(Qt::Key_Tab);
    CHECK(f.pane().text() == QStringLiteral("    one\n        two\n    three\n"));
    key(Qt::Key_Backtab, Qt::ShiftModifier);
    key(Qt::Key_Backtab, Qt::ShiftModifier);
    CHECK(f.pane().text() == QStringLiteral("one\ntwo\nthree\n"));
    text->undo();
    CHECK(f.pane().text() == QStringLiteral("one\n    two\nthree\n"));
    text->undo();
    CHECK(f.pane().text() == QStringLiteral("    one\n        two\n    three\n"));
    text->undo();
    CHECK(f.pane().text() == QStringLiteral("one\n    two\nthree\n"));
    // Shift+Tab on the cursor's line, wherever the cursor is in it
    c = QTextCursor(text->document()->findBlockByNumber(1));
    c.movePosition(QTextCursor::EndOfBlock);
    text->setTextCursor(c);
    key(Qt::Key_Backtab, Qt::ShiftModifier);
    CHECK(f.pane().text() == QStringLiteral("one\ntwo\nthree\n"));
    CHECK(text->textCursor().positionInBlock() == 3);
    f.pane().discard_edit();

    // a file with nothing indented gets a tab
    f.select("tabs.txt");
    REQUIRE(wait_for([&] { return f.pane().text() == QStringLiteral("plain\nlines\n"); }));
    f.pane().button(QStringLiteral("preview-edit"))->click();
    REQUIRE(f.pane().editing());
    text->moveCursor(QTextCursor::Start);
    key(Qt::Key_Tab);
    CHECK(f.pane().text() == QStringLiteral("\tplain\nlines\n"));
    f.pane().discard_edit();
}
