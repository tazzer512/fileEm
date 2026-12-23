// The preview's text, its lines, colours, find and "Show as…", inside a real main window (preview_fixture.h).
#include <QApplication>
#include <QComboBox>
#include <QCoreApplication>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTest>
#include <QTextBlock>
#include <QTextCursor>
#include <QTextDocument>
#include <QToolButton>
#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <cstdio>
#include <iterator>

#include "core/model3mf.h"
#include "core/preview_lines.h"
#include "core/preview_text.h"
#include "core/preview_zoom.h"
#include "preview_fixture.h"
#include "ui/dialogs.h"
#include "ui/mdi.h"
#include "ui/preview_window.h"

using namespace fileem;
using fileem::testing::TempDir;
using ui::PreviewPane;
using namespace fileem::preview_tests;
namespace fs = std::filesystem;
namespace pv = fileem::preview_view;

// Asked for 2026-12-02: the line filter shows only matching lines, wildcards, never a regex.
TEST_CASE("the text's line filter shows only the lines that match, with wildcards", "[ui][qt][preview][lines]") {
    Fixture f;
    write(f.dir / "a.txt", "alpha one\nbeta two\nalpha three\ngamma (x)\n");
    write(f.dir / "b.txt", "nothing\nalpha again\n");
    f.start();
    f.on();
    f.select("a.txt");
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Text; }));
    QToolButton* button = f.pane().button(QStringLiteral("preview-line-filter"));
    REQUIRE(button->isVisibleTo(&f.pane()));
    button->click();
    CHECK(f.pane().line_filter_open());
    QTest::keyClicks(f.pane().line_filter_field(), QStringLiteral("ALPHA"));
    CHECK(f.pane().text() == QStringLiteral("alpha one\nalpha three"));
    CHECK(f.pane().line_filter_count() == QStringLiteral("2 of 4 lines"));
    f.pane().set_line_filter(QStringLiteral("a*t"));
    CHECK(f.pane().text() == QStringLiteral("beta two\nalpha three"));
    f.pane().set_line_filter(QStringLiteral("(x)"));  // not a regex group
    CHECK(f.pane().text() == QStringLiteral("gamma (x)"));  // no empty line after the last one shown
    CHECK(f.pane().button(QStringLiteral("preview-edit"))->isEnabled());  // filtered lines can be edited too

    // another file is shown whole: the filter goes (asked for 2026-12-02)
    f.pane().set_line_filter(QStringLiteral("alpha"));
    f.select("b.txt");
    REQUIRE(wait_for([&] { return f.pane().text() == QStringLiteral("nothing\nalpha again\n"); }));
    CHECK_FALSE(f.pane().line_filter_open());
    CHECK_FALSE(f.pane().line_filtered());
    CHECK(f.pane().line_filter_field()->text().isEmpty());
    CHECK_FALSE(button->isChecked());
    button->click();
    f.pane().set_line_filter(QStringLiteral("alpha"));
    CHECK(f.pane().line_filter_count() == QStringLiteral("1 of 2 lines"));

    // Escape in the field closes the bar and every line shows again
    QTest::keyClick(f.pane().line_filter_field(), Qt::Key_Escape);
    CHECK_FALSE(f.pane().line_filter_open());
    CHECK(f.pane().text() == QStringLiteral("nothing\nalpha again\n"));
    CHECK_FALSE(button->isChecked());
}

// Asked for 2026-12-02: log files show errors red, warnings yellow, debug green, switchable.
// Asked for 2026-12-02: programming languages and formats are coloured; the colours button (shared with
// log files) switches them, on by default.
TEST_CASE("code and formats are coloured by syntax, switched with the colours button", "[ui][qt][preview][syntax]") {
    Fixture f;
    write(f.dir / "a.json", "{\n  \"name\": \"fileEm\",\n  \"n\": 3\n}\n");
    write(f.dir / "b.py", "\"\"\"doc\nmore\"\"\"\ndef f(): return None\n");
    write(f.dir / "notes.txt", "def plain\n");
    f.start();
    f.on();
    f.select("a.json");
    REQUIRE(wait_for([&] { return f.pane().text().startsWith(QStringLiteral("{")); }));
    QToolButton* toggle = f.pane().button(QStringLiteral("preview-colours"));
    REQUIRE(toggle->isVisibleTo(&f.pane()));
    CHECK(toggle->isChecked());
    CHECK(toggle->toolTip() == QStringLiteral("JSON colours: on"));
    CHECK(f.pane().colour_at(1, 2) == ui::mdi::color("syntax-key"));       // "name"
    CHECK(f.pane().colour_at(1, 10) == ui::mdi::color("syntax-string"));   // "fileEm"
    CHECK(f.pane().colour_at(2, 7) == ui::mdi::color("syntax-number"));    // 3
    CHECK_FALSE(f.pane().colour_at(0, 0).isValid());                      // { is plain

    f.select("b.py");  // a string over two lines, then a keyword
    REQUIRE(wait_for([&] { return f.pane().text().startsWith(QStringLiteral("\"\"\"doc")); }));
    CHECK(f.pane().colour_at(1, 0) == ui::mdi::color("syntax-string"));
    CHECK(f.pane().colour_at(2, 0) == ui::mdi::color("syntax-keyword"));
    CHECK(f.pane().colour_at(2, 18) == ui::mdi::color("syntax-literal"));

    // typing while editing colours as it goes
    f.pane().start_edit();
    auto* text = f.pane().findChild<QPlainTextEdit*>(QStringLiteral("preview-text"));
    QTextCursor c(text->document()->findBlockByNumber(2));
    c.insertText(QStringLiteral("# note\n"));
    CHECK(f.pane().colour_at(2, 0) == ui::mdi::color("syntax-comment"));
    f.pane().discard_edit();

    toggle->click();  // off, and kept for the next file
    CHECK_FALSE(f.pane().colours());
    CHECK_FALSE(f.pane().colour_at(2, 0).isValid());
    CHECK(toggle->toolTip() == QStringLiteral("Python colours: off"));
    f.select("a.json");
    REQUIRE(wait_for([&] { return f.pane().text().startsWith(QStringLiteral("{")); }));
    CHECK_FALSE(f.pane().colour_at(1, 2).isValid());
    toggle->click();
    CHECK(f.pane().colour_at(1, 2) == ui::mdi::color("syntax-key"));

    f.select("notes.txt");  // no language: nothing coloured, no button
    REQUIRE(wait_for([&] { return f.pane().text().startsWith(QStringLiteral("def plain")); }));
    CHECK_FALSE(f.pane().colour_at(0, 0).isValid());
    CHECK_FALSE(toggle->isVisibleTo(&f.pane()));
}

TEST_CASE("a log file's lines are coloured by level, and the colours switch off and stay off", "[ui][qt][preview][lines]") {
    Fixture f;
    write(f.dir / "app.log", "INFO start\nERROR broke\nWARN low\nDEBUG detail\n");
    write(f.dir / "b.log", "ERROR again\n");
    write(f.dir / "notes.txt", "ERROR in a note\n");
    f.start();
    f.on();
    f.select("app.log");
    REQUIRE(wait_for([&] { return f.pane().text().startsWith(QStringLiteral("INFO")); }));
    QToolButton* toggle = f.pane().button(QStringLiteral("preview-colours"));
    REQUIRE(toggle->isVisibleTo(&f.pane()));
    CHECK(toggle->isChecked());
    CHECK_FALSE(f.pane().line_colour(0).isValid());
    CHECK(f.pane().line_colour(1) == ui::mdi::color("log-error"));
    CHECK(f.pane().line_colour(2) == ui::mdi::color("log-warning"));
    CHECK(f.pane().line_colour(3) == ui::mdi::color("log-debug"));
    CHECK(f.pane().line_colour(1).red() > f.pane().line_colour(1).green());    // red
    CHECK(f.pane().line_colour(3).green() > f.pane().line_colour(3).red());    // green

    toggle->click();
    CHECK_FALSE(f.pane().colours());
    CHECK_FALSE(f.pane().line_colour(1).isValid());
    f.select("b.log");  // kept for the next log
    REQUIRE(wait_for([&] { return f.pane().text().startsWith(QStringLiteral("ERROR again")); }));
    CHECK_FALSE(f.pane().line_colour(0).isValid());
    toggle->click();
    CHECK(f.pane().line_colour(0) == ui::mdi::color("log-error"));

    f.select("notes.txt");  // not a log: no colours, no switch
    REQUIRE(wait_for([&] { return f.pane().text().startsWith(QStringLiteral("ERROR in")); }));
    CHECK_FALSE(f.pane().line_colour(0).isValid());
    CHECK_FALSE(toggle->isVisibleTo(&f.pane()));
}

// Asked for 2026-12-07 (exactly one level and a box as wide as its text since 2026-12-08).
TEST_CASE("a log file's level box shows the lines at one level, with the line filter too",
          "[ui][qt][preview][lines]") {
    Fixture f;
    write(f.dir / "a.log", "INFO start\nDEBUG cache\nERROR boom\n    at Main.run\nWARN slow\nINFO end\n");
    write(f.dir / "b.log", "TRACE x\nFATAL y\n");
    write(f.dir / "notes.txt", "ERROR not a log\nINFO\n");
    f.start();
    f.on();
    f.select("a.log");
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Text; }));
    QComboBox* box = f.pane().log_level_box();
    REQUIRE(box->isVisibleTo(&f.pane()));
    QStringList items;
    for (int i = 0; i < box->count(); ++i) {
        items << box->itemText(i);
    }
    CHECK(items == QStringList{"All", "Fatal", "Error", "Warning", "Info", "Debug", "Trace"});
    CHECK(box->currentText() == QStringLiteral("All"));
    CHECK(f.pane().log_level_count().isEmpty());

    // as wide as its text and the arrow, not stretched by the tool row
    QApplication::processEvents();
    CHECK(box->width() == box->sizeHint().width());
    CHECK(box->width() < box->fontMetrics().horizontalAdvance(QStringLiteral("Warning")) + 60);
    box->setCurrentIndex(box->findText(QStringLiteral("Error")));  // as picking it does
    CHECK(f.pane().text() == QStringLiteral("ERROR boom\n    at Main.run"));  // the stack trace goes along
    CHECK(f.pane().log_level_count() == QStringLiteral("2 of 6 lines"));
    box->setCurrentIndex(box->findText(QStringLiteral("Warning")));
    CHECK(f.pane().text() == QStringLiteral("WARN slow"));  // not the error above it
    box->setCurrentIndex(box->findText(QStringLiteral("Info")));
    CHECK(f.pane().text() == QStringLiteral("INFO start\nINFO end"));

    // with the line filter: lines that pass both
    f.pane().set_line_filter_open(true);
    f.pane().set_line_filter(QStringLiteral("s"));
    CHECK(f.pane().text() == QStringLiteral("INFO start"));
    CHECK(f.pane().line_filter_count() == QStringLiteral("1 of 6 lines"));
    f.pane().set_line_filter_open(false);

    // kept for the next log file; a file that isn't a log has no box and shows every line
    box->setCurrentIndex(box->findText(QStringLiteral("Fatal")));
    CHECK(f.pane().text().isEmpty());
    CHECK(f.pane().log_level_count() == QStringLiteral("0 of 6 lines"));
    f.select("b.log");
    REQUIRE(wait_for([&] { return f.pane().text() == QStringLiteral("FATAL y"); }));
    CHECK(box->currentText() == QStringLiteral("Fatal"));
    f.select("notes.txt");
    REQUIRE(wait_for([&] { return f.pane().text() == QStringLiteral("ERROR not a log\nINFO\n"); }));
    CHECK_FALSE(box->isVisibleTo(&f.pane()));
    CHECK(f.pane().log_level_count().isEmpty());

    // All shows every line again
    f.select("a.log");
    REQUIRE(wait_for([&] { return f.pane().log_level_count() == QStringLiteral("0 of 6 lines"); }));
    box->setCurrentIndex(0);
    CHECK(f.pane().text() == QStringLiteral("INFO start\nDEBUG cache\nERROR boom\n    at Main.run\nWARN slow\nINFO end\n"));
    CHECK(f.pane().log_level_count().isEmpty());
}

TEST_CASE("text has a word wrap button, off by default, kept for the next text and hidden for pictures",
          "[ui][qt][preview]") {
    Fixture f;
    write(f.dir / "a.txt", std::string(400, 'x') + " " + std::string(400, 'y'));
    write(f.dir / "b.txt", "more text");
    f.start();
    f.on();
    f.select("a.txt");
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Text; }));
    QToolButton* wrap = f.pane().button(QStringLiteral("preview-wrap"));
    REQUIRE(wrap != nullptr);
    CHECK(wrap->isVisibleTo(&f.pane()));
    CHECK_FALSE(wrap->isChecked());
    CHECK_FALSE(f.pane().text_wraps());
    QCoreApplication::processEvents();
    CHECK(f.pane().h_bar()->maximum() > 0);  // a long line runs on

    wrap->click();
    CHECK(wrap->isChecked());
    CHECK(f.pane().text_wraps());
    REQUIRE(wait_for([&] { return f.pane().h_bar()->maximum() == 0; }));  // nothing to scroll sideways

    f.select("b.txt");
    REQUIRE(wait_for([&] { return f.pane().text() == QStringLiteral("more text"); }));
    CHECK(f.pane().text_wraps());  // the choice stays for the next file

    f.pane().show_image(QImage(8, 8, QImage::Format_RGB32));
    CHECK_FALSE(wrap->isVisibleTo(&f.pane()));
}

TEST_CASE("the text preview finds: every match marked, Enter and Shift+Enter step round, Escape closes",
          "[ui][qt][preview]") {
    Fixture f;
    write(f.dir / "a.txt", "Apple pie\nno fruit here\napple juice\nAPPLE tart\n");
    write(f.dir / "b.txt", "one apple only");
    f.start();
    f.on();
    f.select("a.txt");
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Text; }));
    QToolButton* find = f.pane().button(QStringLiteral("preview-find"));
    REQUIRE(find != nullptr);
    CHECK(find->isVisibleTo(&f.pane()));
    CHECK_FALSE(f.pane().find_open());
    find->click();
    REQUIRE(f.pane().find_open());
    QLineEdit* field = f.pane().find_field();
    REQUIRE(wait_for([&] { return field->hasFocus(); }));

    QTest::keyClicks(field, QStringLiteral("apple"));  // through the window's key filter, like typing
    CHECK(f.pane().find_matches() == 3);  // case does not matter
    CHECK(f.pane().find_current() == 1);
    CHECK(f.pane().selected_text() == QStringLiteral("Apple"));
    auto* count = f.pane().findChild<QLabel*>(QStringLiteral("preview-find-count"));
    CHECK(count->text() == QStringLiteral("1 of 3"));
    QTest::keyClick(field, Qt::Key_Return);
    CHECK(f.pane().find_current() == 2);
    CHECK(f.pane().selected_text() == QStringLiteral("apple"));
    QTest::keyClick(field, Qt::Key_Return);
    QTest::keyClick(field, Qt::Key_Return);  // round the end
    CHECK(f.pane().find_current() == 1);
    QTest::keyClick(field, Qt::Key_Return, Qt::ShiftModifier);  // and back round the start
    CHECK(f.pane().find_current() == 3);
    CHECK(f.pane().selected_text() == QStringLiteral("APPLE"));
    f.pane().button(QStringLiteral("preview-find-previous"))->click();
    CHECK(f.pane().find_current() == 2);

    QTest::keyClicks(field, QStringLiteral("x"));
    CHECK(f.pane().find_matches() == 0);
    CHECK(count->text() == QStringLiteral("No matches"));
    QTest::keyClick(field, Qt::Key_Backspace);
    CHECK(f.pane().find_matches() == 3);

    // another text file: the same term is looked for in it
    f.select("b.txt");
    REQUIRE(wait_for([&] { return f.pane().text() == QStringLiteral("one apple only"); }));
    CHECK(f.pane().find_open());
    CHECK(f.pane().find_matches() == 1);

    QTest::keyClick(field, Qt::Key_Escape);
    CHECK_FALSE(f.pane().find_open());
    CHECK_FALSE(find->isChecked());
    CHECK(f.pane().find_matches() == 0);
    CHECK(f.pane().content() == PreviewPane::Content::Text);  // Escape closed only the find bar

    find->click();
    CHECK(f.pane().find_matches() == 1);  // the term is kept
    f.pane().show_image(QImage(8, 8, QImage::Format_RGB32));
    CHECK_FALSE(f.pane().find_open());
    CHECK_FALSE(find->isVisibleTo(&f.pane()));
    f.pane().show_text(QStringLiteral("apple again"));  // on until closed: back with the next text
    CHECK(f.pane().find_open());
    CHECK(f.pane().find_matches() == 1);
}

TEST_CASE("a long text shows its start, then the rest piece by piece while the view stays put",
          "[ui][qt][preview][whole-text]") {
    Fixture f;
    const WholeTextLimits limits(100 * 1024, 0);  // several pieces after the first 256 KB
    ui::PreviewWindow::hold_pieces_for_tests(true);
    const std::string content = long_text(700 * 1024);
    write(f.dir / "long.txt", content);
    f.start();
    f.on();
    QToolButton* edit = f.pane().button(QStringLiteral("preview-edit"));

    f.select("long.txt");
    REQUIRE(wait_for([&] { return f.pane().text().startsWith(QStringLiteral("line 0")); }));
    const QString reading = QString::fromStdString(pv::reading_note());
    CHECK(f.pane().text().endsWith(reading));  // it says the rest is coming
    CHECK_FALSE(edit->isEnabled());
    CHECK(edit->toolTip().contains(QStringLiteral("still being read")));

    // the find bar on a term, the reader somewhere in the text, before the rest comes
    f.pane().button(QStringLiteral("preview-find"))->click();
    QTest::keyClicks(f.pane().find_field(), QStringLiteral("needle"));
    const int before = f.pane().find_matches();
    CHECK(before > 0);
    QTest::keyClick(f.pane().find_field(), Qt::Key_Return);
    const int current = f.pane().find_current();
    CHECK(current == 2);
    auto* text = f.pane().findChild<QPlainTextEdit*>(QStringLiteral("preview-text"));
    const int scrolled = text->verticalScrollBar()->value();
    CHECK(scrolled > 0);
    const QString selected = f.pane().selected_text();

    ui::PreviewWindow::hold_pieces_for_tests(false);
    f.preview().resume_pieces_for_tests();
    REQUIRE(wait_for([&] { return f.pane().text() == QString::fromStdString(content); }, 20000));
    // every piece, nothing twice, the note gone; the view as it was
    CHECK(text->verticalScrollBar()->value() == scrolled);
    CHECK(f.pane().selected_text() == selected);
    CHECK(f.pane().find_current() == current);
    CHECK(f.pane().find_matches() > before);  // the needles of the rest
    CHECK(edit->isEnabled());                 // now the whole file is here
    CHECK_FALSE(text->document()->isUndoAvailable());

    // the quick edit saves the whole file
    edit->click();
    text->moveCursor(QTextCursor::Start);
    text->insertPlainText(QStringLiteral("top\n"));
    f.pane().button(QStringLiteral("preview-text-save"))->click();
    REQUIRE(wait_for([&] { return !f.pane().editing(); }));
    CHECK(read_all(f.dir / "long.txt") == "top\n" + content);
}

TEST_CASE("another file drops the rest of a long text still being read", "[ui][qt][preview][whole-text]") {
    Fixture f;
    const WholeTextLimits limits(64 * 1024, 0);
    ui::PreviewWindow::hold_pieces_for_tests(true);
    write(f.dir / "long.txt", long_text(500 * 1024));
    write(f.dir / "short.txt", "short\n");
    f.start();
    f.on();
    f.select("long.txt");
    REQUIRE(wait_for([&] { return f.pane().text().startsWith(QStringLiteral("line 0")); }));
    f.select("short.txt");
    REQUIRE(wait_for([&] { return f.pane().text() == QStringLiteral("short\n"); }));
    ui::PreviewWindow::hold_pieces_for_tests(false);
    f.preview().resume_pieces_for_tests();  // the long file's next piece: not for what shows now
    for (int i = 0; i < 10; ++i) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    }
    CHECK(f.pane().text() == QStringLiteral("short\n"));
}

TEST_CASE("a long text stops at the whole file's limit and says so; Latin-1 and CRLF read on as they began",
          "[ui][qt][preview][whole-text]") {
    Fixture f;
    const WholeTextLimits limits(64 * 1024, 400 * 1024);
    const std::string huge = long_text(900 * 1024);
    write(f.dir / "huge.txt", huge);
    // Latin-1 (the é as one byte) with "\r\n" lines, one of them split by the first 256 KB
    std::string latin;
    for (const char c : long_text(300 * 1024, true)) {
        if (static_cast<unsigned char>(c) == 0xC3) {
            continue;
        }
        latin += static_cast<unsigned char>(c) == 0xA9 ? '\xE9' : c;
    }
    const std::size_t cut = preview::MAX_TEXT_BYTES;
    while (latin[cut - 1] != '\r') {  // push the line ends along until one is split by the cut
        latin.insert(latin.begin() + static_cast<std::ptrdiff_t>(latin.find('\r', cut - 200)), 'x');
    }
    REQUIRE(latin.substr(cut - 1, 2) == "\r\n");
    write(f.dir / "latin.txt", latin);
    f.start();
    f.on();
    QToolButton* edit = f.pane().button(QStringLiteral("preview-edit"));

    f.select("huge.txt");
    const QString limit_note = QString::fromStdString(pv::truncated_note(400 * 1024));
    CHECK(limit_note.contains(QStringLiteral("400 KB")));
    REQUIRE(wait_for([&] { return f.pane().text().endsWith(limit_note); }, 20000));
    const QString body = f.pane().text().chopped(limit_note.size());
    CHECK(QString::fromStdString(huge).startsWith(body));
    CHECK(body.toUtf8().size() <= 400 * 1024);
    CHECK(body.toUtf8().size() > 390 * 1024);
    CHECK_FALSE(edit->isEnabled());  // not the whole file

    f.select("latin.txt");
    QString expected = QString::fromLatin1(latin.data(), static_cast<qsizetype>(latin.size()));
    expected.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));  // one line end each, also the split one
    REQUIRE(wait_for([&] { return f.pane().text() == expected; }, 20000));
    CHECK(edit->isEnabled());
}

TEST_CASE("a file without a preview offers itself as text or raw", "[ui][qt][preview][showas]") {
    Fixture f;
    write(f.dir / "a.bin", std::string("ab\0\1\2cd", 7));
    write(f.dir / "b.bin", std::string("\0\1\2\3", 4));
    write(f.dir / "empty.bin", "");
    fs::create_directories(f.dir / "sub");
    f.start();
    f.on();
    f.select("a.bin");
    REQUIRE(f.settled());
    REQUIRE(f.pane().content() == PreviewPane::Content::Message);
    QPushButton* as_text = button(f.pane(), "preview-as-text");
    QPushButton* as_raw = button(f.pane(), "preview-as-raw");
    REQUIRE(as_text->isVisible());
    REQUIRE(as_raw->isVisible());
    as_raw->click();
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Text; }));
    CHECK(f.pane().text().startsWith(QStringLiteral("00000000  61 62 00 01 02 63 64")));

    // another file starts with what its own name and content say
    f.select("b.bin");
    REQUIRE(f.settled());
    CHECK(f.pane().content() == PreviewPane::Content::Message);
    CHECK(f.pane().view_as() == preview::ViewAs::Auto);
    f.select("a.bin");
    REQUIRE(f.settled());
    REQUIRE(f.pane().content() == PreviewPane::Content::Message);
    as_text->click();
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Text; }));
    CHECK(f.pane().text().startsWith(QStringLiteral("ab")));
    CHECK(f.pane().text().endsWith(QStringLiteral("cd")));

    // nothing to read in an empty file or a folder: no buttons
    for (const char* name : {"empty.bin", "sub"}) {
        INFO(name);
        f.select(name);
        REQUIRE(f.settled());
        CHECK_FALSE(as_text->isVisible());
    }
}

TEST_CASE("Show as changes how a text file is shown and names the choice", "[ui][qt][preview][showas]") {
    Fixture f;
    write(f.dir / "settings.txt", "# Title\n\n**bold**\n");
    write_bytes(f.dir / "dot.png", png(3, 2));
    f.start();
    f.on();
    f.select("settings.txt");
    REQUIRE(f.settled());
    auto* show_as = f.pane().findChild<QToolButton*>(QStringLiteral("preview-show-as"));
    REQUIRE(show_as != nullptr);
    CHECK(show_as->isVisible());
    CHECK(show_as->isEnabled());
    CHECK(view_action(f.pane(), preview::ViewAs::Auto)->isChecked());
    CHECK(view_action(f.pane(), preview::ViewAs::Java) == nullptr);  // only for a compiled class

    view_action(f.pane(), preview::ViewAs::Markdown)->trigger();
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Markdown; }));
    CHECK(view_action(f.pane(), preview::ViewAs::Markdown)->isChecked());
    CHECK_FALSE(view_action(f.pane(), preview::ViewAs::Auto)->isChecked());

    view_action(f.pane(), preview::ViewAs::Auto)->trigger();
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Text; }));
    CHECK(f.pane().text().startsWith(QStringLiteral("# Title")));

    // a picture has no text to show another way
    f.select("dot.png");
    REQUIRE(wait_for([&] { return f.pane().content() == PreviewPane::Content::Image; }));
    CHECK_FALSE(show_as->isVisible());
}

TEST_CASE("a file that is one huge line shows its start; checks and Format have all of it", "[ui][qt][preview][hang]") {
    Fixture f;
    const WholeTextLimits limits(256 * 1024, 0);
    std::string json = "[";
    while (json.size() < 1200 * 1024) {
        json += "{\"key\":\"value\",\"n\":12345},";
    }
    json += "0]";
    write(f.dir / "min.json", json);
    write(f.dir / "small.json", "{\"a\":1}");
    f.start();
    f.on();
    f.select("min.json");
    // the end of the line can't have been seen in the view: the check read the whole text
    REQUIRE(wait_for([&] { return f.pane().check_text().contains(QStringLiteral("Valid JSON")); }, 20000));
    CHECK(f.pane().text().size() < 120'000);
    CHECK(f.pane().text().startsWith(QStringLiteral("[{\"key\":\"value\"")));
    CHECK(f.pane().text().endsWith(QStringLiteral(" characters long; only its start is shown)")));
    QToolButton* edit = f.pane().button(QStringLiteral("preview-edit"));
    CHECK_FALSE(edit->isEnabled());  // a save from this view would lose the rest
    CHECK(edit->toolTip().contains(QStringLiteral("too long to edit")));
    // formatted it has ordinary lines: all of it shows, and it can be edited
    f.pane().format_text(PreviewPane::FormatAction::View);
    REQUIRE(wait_for([&] { return f.pane().text().size() > 1'000'000; }, 20000));
    CHECK(f.pane().text().trimmed().endsWith(QStringLiteral("0\n]")));
    CHECK(edit->isEnabled());
    f.select("small.json");  // the next file is a normal one again
    REQUIRE(wait_for([&] { return f.pane().text() == QStringLiteral("{\"a\":1}"); }));
    CHECK(edit->isEnabled());
}

TEST_CASE("huge lines between others are cut the same way however the text comes in", "[ui][qt][preview][whole-text][hang]") {
    Fixture f;
    const WholeTextLimits limits(100 * 1024, 0);  // the huge lines span several pieces
    const std::string content = long_text(200 * 1024) + "\n" + std::string(250 * 1024, 'a') + "\nbetween\n" +
                                std::string(150 * 1024, 'b') + "\n" + long_text(150 * 1024) + "\n" + std::string(20'000, 'c');
    write(f.dir / "mixed.txt", content);
    f.start();
    f.on();
    const QString whole = QString::fromStdString(content);
    const auto cut = preview::cut_long_lines(whole.toStdU16String());
    REQUIRE(cut.has_value());
    const QString expected = QString::fromStdU16String(*cut);
    REQUIRE(expected.count(QLatin1Char('\n')) == whole.count(QLatin1Char('\n')));
    f.select("mixed.txt");
    CHECK(wait_for([&] { return f.pane().text() == expected; }, 20000));
    // the line filter works on the whole text, and without it the view is as before
    f.pane().button(QStringLiteral("preview-line-filter"))->click();
    f.pane().set_line_filter(QStringLiteral("between"));
    CHECK(wait_for([&] { return f.pane().text().startsWith(QStringLiteral("between")); }));
    f.pane().set_line_filter({});
    CHECK(wait_for([&] { return f.pane().text() == expected; }));
}

TEST_CASE("the rest of a long text comes in pieces small enough for the window", "[ui][qt][preview][whole-text][hang]") {
    Fixture f;  // with the app's own piece size
    std::string content;
    while (content.size() < 3 * 1024 * 1024) {
        content += "a short line of text\n";
    }
    write(f.dir / "short-lines.txt", content);
    f.start();
    f.on();
    int most = 0;
    auto* view = f.pane().findChild<QPlainTextEdit*>(QStringLiteral("preview-text"));
    REQUIRE(view != nullptr);
    QObject::connect(view->document(), &QTextDocument::contentsChange, view,
                     [&most](int, int, int added) { most = std::max(most, added); });
    f.select("short-lines.txt");
    REQUIRE(wait_for([&] { return f.pane().text().size() == static_cast<qsizetype>(content.size()); }, 20000));
    CHECK(most > 0);
    CHECK(most <= 1100 * 1024);
}
