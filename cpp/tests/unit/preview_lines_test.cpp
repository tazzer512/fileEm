// The text preview's line tools: the line filter, log levels and saving a quick edit in the file's own
// encoding and line ends.
#include <catch2/catch_test_macros.hpp>
#include <stdexcept>
#include <string>
#include <vector>

#include "core/preview_lines.h"
#include "core/preview_text.h"

using namespace fileem::preview;

namespace {

std::vector<std::uint8_t> bytes(std::string_view s) {
    return {s.begin(), s.end()};
}

std::string str(const std::vector<std::uint8_t>& b) {
    return {b.begin(), b.end()};
}

}  // namespace

TEST_CASE("the line filter: wildcards anywhere in the line, case ignored, never a regex", "[preview][lines]") {
    CHECK(LineMatcher("err").matches("an ERROR here"));
    CHECK_FALSE(LineMatcher("err").matches("all fine"));
    CHECK(LineMatcher("con*fail").matches("connection failed"));
    CHECK_FALSE(LineMatcher("con*fail").matches("failed connection"));
    CHECK(LineMatcher("a?c").matches("xxabcxx"));
    CHECK_FALSE(LineMatcher("a?c").matches("ac"));
    CHECK(LineMatcher("").matches("anything"));
    CHECK(LineMatcher("*").matches(""));
    // regex characters are themselves
    CHECK(LineMatcher("a.b").matches("a.b"));
    CHECK_FALSE(LineMatcher("a.b").matches("axb"));
    CHECK(LineMatcher("[x]+").matches("got [x]+ here"));
    CHECK_FALSE(LineMatcher("^start").matches("start"));
    // other scripts fold too
    CHECK(LineMatcher("ÄRGER").matches("viel ärger"));
    // many stars on a long line stay fast (no exponential backtracking)
    CHECK_FALSE(LineMatcher("*a*a*a*a*a*a*a*a*b").matches(std::string(5000, 'a')));
}

TEST_CASE("lines split and join back, the part after a final line end is no line", "[preview][lines]") {
    using V = std::vector<std::string>;
    CHECK(split_lines("a\r\nb\n") == V{"a", "b", ""});
    CHECK(join_lines(split_lines("a\nb\n")) == "a\nb\n");
    CHECK(join_lines(split_lines("a\nb")) == "a\nb");
    CHECK(line_count(split_lines("a\nb\n")) == 2);
    CHECK(line_count(split_lines("a\nb")) == 2);
    CHECK(line_count(split_lines("")) == 0);
    const auto lines = split_lines("one error\ntwo ok\nthree error\n");
    CHECK(matching_lines(lines, LineMatcher("error")) == std::vector<std::size_t>{0, 2});
    CHECK(matching_lines(lines, LineMatcher("*")) == std::vector<std::size_t>{0, 1, 2});  // never the empty end
}

namespace {

/// The whole text after editing the view of `text` filtered by `pattern` into `view`.
std::string merged(const std::string& text, const std::string& pattern, const std::string& view) {
    const auto lines = split_lines(text);
    const auto shown = matching_lines(lines, LineMatcher(pattern));
    // an empty view has no lines (as the pane reads it)
    return join_lines(merge_filtered_edit(lines, shown, view.empty() ? std::vector<std::string>{} : split_lines(view)));
}

}  // namespace

TEST_CASE("an edit of filtered lines goes back where they were; hidden lines stay as and where they are",
          "[preview][lines]") {
    const std::string text = "A x\nh1\nB x\nh2\nC x\n";  // the filter "x" shows A, B, C
    CHECK(merged(text, "x", "A x\nB x\nC x") == text);                      // nothing changed
    CHECK(merged(text, "x", "A x\nB changed x\nC x") == "A x\nh1\nB changed x\nh2\nC x\n");
    CHECK(merged(text, "x", "A x\nC x") == "A x\nh1\nh2\nC x\n");           // B removed
    CHECK(merged(text, "x", "B x\nC x") == "h1\nB x\nh2\nC x\n");           // A removed: B stays after h1
    CHECK(merged(text, "x", "A x\nnew\nB x\nC x") == "A x\nnew\nh1\nB x\nh2\nC x\n");  // right after A
    CHECK(merged(text, "x", "top\nA x\nB x\nC x") == "top\nA x\nh1\nB x\nh2\nC x\n");
    CHECK(merged(text, "x", "A x\nB x\nC x\nend") == "A x\nh1\nB x\nh2\nC x\nend\n");
    CHECK(merged(text, "x", "") == "h1\nh2\n");                              // every shown line removed
    CHECK(merged(text, "zzz", "added") == "A x\nh1\nB x\nh2\nC x\nadded\n");  // nothing shown: at the end
    // a changed line and a removed one in one place
    CHECK(merged(text, "x", "A x\nB2 x") == "A x\nh1\nB2 x\nh2\n");
    // duplicates: the unchanged copies are found again in order
    CHECK(merged("d x\nh\nd x\n", "x", "d x\nd x\nd x") == "d x\nh\nd x\nd x\n");
    // \r\n lines: the '\r' never counts as a change and is never returned (the save puts the file's line ends back)
    CHECK(merged("A x\r\nh1\r\nB x\r\n", "x", "A x\nB y x") == "A x\nh1\nB y x\n");
}

TEST_CASE("a log line's level is its first level word", "[preview][lines]") {
    CHECK(log_level("2026-12-02 10:00 ERROR could not open") == LogLevel::Error);
    CHECK(log_level("[err] disk") == LogLevel::Error);
    CHECK(log_level("FATAL: out of memory") == LogLevel::Error);
    CHECK(log_level("java.lang.Exception thrown") == LogLevel::Error);
    CHECK(log_level("W WARN low space") == LogLevel::Warning);
    CHECK(log_level("warning: deprecated") == LogLevel::Warning);
    CHECK(log_level("DEBUG: error handled") == LogLevel::Debug);  // the first one decides
    CHECK(log_level("<trace> enter") == LogLevel::Debug);
    CHECK(log_level("INFO all good") == LogLevel::None);
    CHECK(log_level("terrible errors") == LogLevel::None);  // whole words only
    CHECK(log_level("") == LogLevel::None);
    CHECK(is_log("app.log"));
    CHECK(is_log("APP.LOG"));
    CHECK(is_log("syslog.log.12"));
    CHECK_FALSE(is_log("notes.txt"));
    CHECK_FALSE(is_log("blog"));
    CHECK_FALSE(is_log("x.log.gz"));
}

TEST_CASE("a log line's severity is its first level word, info and trace included", "[preview][lines]") {
    CHECK(log_severity("2026-12-02 10:00 FATAL out of memory") == Severity::Fatal);
    CHECK(log_severity("<crit> disk gone") == Severity::Fatal);
    CHECK(log_severity("[err] disk") == Severity::Error);
    CHECK(log_severity("SEVERE: lost connection") == Severity::Error);
    CHECK(log_severity("java.lang.Exception thrown") == Severity::Error);
    CHECK(log_severity("W WARN low space") == Severity::Warning);
    CHECK(log_severity("INFO: 0 errors") == Severity::Info);  // the first one decides
    CHECK(log_severity("notice: restarted") == Severity::Info);
    CHECK(log_severity("DEBUG: error handled") == Severity::Debug);
    CHECK(log_severity("<trace> enter") == Severity::Trace);
    CHECK_FALSE(log_severity("    at com.example.Main.run(Main.java:12)"));
    CHECK_FALSE(log_severity("terrible errors, everything is fine"));  // whole words; "fine" is no level
    CHECK_FALSE(log_severity(""));
}

// asked for 2026-12-08: a level shows only its own lines, not the more severe ones too
TEST_CASE("the level box shows exactly one level; lines without a level and indented lines go with the line above",
          "[preview][lines]") {
    using Idx = std::vector<std::size_t>;
    const auto lines = split_lines(
        "started\n"                     // 0: no level yet
        "INFO up\n"                     // 1
        "DEBUG cache warm\n"            // 2
        "ERROR boom\n"                  // 3
        "    at Main.run\n"             // 4: the error's stack trace
        "\tat com.info.Debug.trace\n"   // 5: level words in an indented line don't start an entry
        "WARN slow\n"                   // 6
        "TRACE enter\n"                 // 7
        "FATAL gone\n"                  // 8
        "INFO back\n");                 // 9 (the empty part after it is no line)
    CHECK(lines_at_level(lines, std::nullopt) == Idx{0, 1, 2, 3, 4, 5, 6, 7, 8, 9});
    CHECK(lines_at_level(lines, Severity::Trace) == Idx{7});  // the line before any level is out
    CHECK(lines_at_level(lines, Severity::Debug) == Idx{2});
    CHECK(lines_at_level(lines, Severity::Info) == Idx{1, 9});
    CHECK(lines_at_level(lines, Severity::Warning) == Idx{6});
    CHECK(lines_at_level(lines, Severity::Error) == Idx{3, 4, 5});
    CHECK(lines_at_level(lines, Severity::Fatal) == Idx{8});
    CHECK(lines_at_level({}, Severity::Error).empty());
    // an indented first line has no entry to continue: its own level counts
    CHECK(lines_at_level(split_lines("  WARN a\nx\n"), Severity::Warning) == Idx{0, 1});
}

TEST_CASE("an unchanged edit saves the very same bytes, whatever the encoding and line ends", "[preview][lines]") {
    const std::vector<std::string> files = {
        "plain\nlines\n",
        "windows\r\nlines\r\n",
        "\xEF\xBB\xBFwith a byte order mark \xC3\xA9\n",
        "latin-1 caf\xE9\n",        // not UTF-8: read as Latin-1
        "no line end at the end",
        "",
    };
    for (const std::string& f : files) {
        const auto on_disk = bytes(f);
        const std::string loaded = decode(on_disk, false);
        // the editor gives '\n' line ends
        std::string edited;
        for (char c : loaded) {
            if (c != '\r') {
                edited += c;
            }
        }
        CHECK(str(encode_edit(on_disk, loaded, edited)) == f);
        CHECK(str(encode_edit(on_disk, loaded, loaded)) == f);  // "\r\n" from the editor too
    }
}

TEST_CASE("an edit keeps the file's encoding and line ends", "[preview][lines]") {
    auto f = bytes("a\r\nb\r\n");
    CHECK(str(encode_edit(f, decode(f, false), "a\nnew\nb\n")) == "a\r\nnew\r\nb\r\n");
    f = bytes("\xEF\xBB\xBFx\n");
    CHECK(str(encode_edit(f, decode(f, false), "\xC3\xA9")) == "\xEF\xBB\xBF\xC3\xA9");
    f = bytes("caf\xE9\n");  // Latin-1
    CHECK(str(encode_edit(f, decode(f, false), "\xC3\xA0 la caf\xC3\xA9\n")) == "\xE0 la caf\xE9\n");
    CHECK_THROWS_AS(encode_edit(f, decode(f, false), "\xE2\x82\xAC"), std::runtime_error);  // no € in Latin-1
}

TEST_CASE("an edit is refused when the file changed, was read only in part or mixes line ends", "[preview][lines]") {
    const auto f = bytes("one\ntwo\n");
    CHECK_THROWS_AS(encode_edit(bytes("one\ntwo\nthree\n"), "one\ntwo\n", "x"), std::runtime_error);
    CHECK_FALSE(edit_refusal("one\ntwo\n", false));
    CHECK(edit_refusal("one\ntwo\n", true));
    CHECK(edit_refusal("one\r\ntwo\n", false));
    CHECK(edit_refusal("old mac\rlines\r", false));
    CHECK_THROWS_AS(encode_edit(bytes("a\r\nb\n"), "a\r\nb\n", "a\nb\n"), std::runtime_error);
    CHECK(str(encode_edit(f, "one\ntwo\n", "one\n")) == "one\n");
}

// Asked for 2026-12-07: Tab and Shift+Tab while editing use the file's own indentation.
TEST_CASE("Tab indents with the file's own indentation, Shift+Tab takes one step away", "[preview][lines][edit]") {
    using fileem::text_check::Kind;
    CHECK(edit_indent("a\n\tb\n\t\tc\n", std::nullopt) == "\t");
    CHECK(edit_indent("a\n    b\n        c\n", std::nullopt) == "    ");
    CHECK(edit_indent("a\n  b\n", std::nullopt) == "  ");
    CHECK(edit_indent("no indentation\nat all\n", std::nullopt) == "\t");  // a plain text file: a tab
    CHECK(edit_indent("a: 1\n", Kind::Yaml) == "  ");                       // YAML can't hold tabs
    CHECK(edit_indent("{\n    \"a\": 1\n}\n", Kind::Json) == "    ");

    CHECK(indent_at(0, "\t") == "\t");
    CHECK(indent_at(0, "    ") == "    ");
    CHECK(indent_at(1, "    ") == "   ");  // to the next stop
    CHECK(indent_at(4, "    ") == "    ");
    CHECK(indent_at(5, "  ") == " ");

    CHECK(outdent_width("\tx", "    ") == 1);
    CHECK(outdent_width("      x", "    ") == 4);
    CHECK(outdent_width("  x", "    ") == 2);  // fewer than a step: what is there
    CHECK(outdent_width("x", "    ") == 0);
    CHECK(outdent_width("        x", "\t") == 4);  // spaces in a tab-indented file: a tab's width of them
    CHECK(outdent_width("", "  ") == 0);
}

TEST_CASE("only very long lines are cut, with a note, and never half a character", "[preview][lines][hang]") {
    CHECK_FALSE(cut_long_lines(u"").has_value());
    CHECK_FALSE(cut_long_lines(u"short\nlines\n", 5, 0).has_value());
    const std::u16string note = u" \u2026 (this line is 8 characters long; only its start is shown)";
    CHECK(cut_long_lines(u"a\n12345678\nb\n", 5, 0) == u"a\n12345" + note + u"\nb\n");
    CHECK(cut_long_lines(u"12345678", 5, 2) == u"1234567" + note);
    // the budget is for all lines together: the first takes 3, one is left for the second
    CHECK(cut_long_lines(u"12345678\r12345678", 5, 4) == u"12345678\r123456" + note);
    CHECK_FALSE(cut_long_lines(u"12345678", 5, 3).has_value());
    // U+1F600 is two units: cut before it, not in it
    CHECK(cut_long_lines(u"1234\U0001F600\U0001F600", 5, 0) == u"1234" + note);
}
