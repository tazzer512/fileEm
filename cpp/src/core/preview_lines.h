#pragma once
// The text preview's line tools, toolkit-free: the line filter (wildcards, never a regex), the levels of
// log lines (their colours) and turning an edited text back into the file's own bytes for the quick edit.

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "core/text_check.h"

namespace fileem::preview {

// ---- the line filter ----

/// A line filter: `*` is any run of characters, `?` one character, everything else itself (no regex), case ignored.
/// It matches anywhere in the line ("err" finds "an error"); an empty pattern matches every line.
class LineMatcher {
public:
    explicit LineMatcher(std::string_view pattern);
    bool matches(std::string_view line) const;
    bool empty() const { return pattern_.empty(); }

private:
    std::vector<char32_t> pattern_;  // folded, with a * at both ends
};

/// The text's lines, split at '\n' with a '\r' before it dropped ("a\r\nb\n" gives "a", "b", ""): the last part is
/// what follows the last line end (empty when the text ends with one), so joining them with '\n' gives the text back
/// with '\n' line ends.
std::vector<std::string> split_lines(std::string_view text);
std::string join_lines(const std::vector<std::string>& lines);
/// The indexes of the lines that match (the empty part after a final line end never does: it is no line).
std::vector<std::size_t> matching_lines(const std::vector<std::string>& lines, const LineMatcher& matcher);
/// How many lines a split text has (the empty part after a final line end is not one).
std::size_t line_count(const std::vector<std::string>& lines);

/// The whole text's lines after an edit made while only some lines showed (the line filter). `lines` are the whole
/// text's (split_lines), `shown` the indexes of the ones the view showed (ascending), `edited` the view's lines now.
/// Lines the filter hid stay as and where they were. Shown lines left as they were are found again (common start
/// and end, then the longest common subsequence); changed or removed shown lines are replaced where the first of
/// them was; new lines go right after the shown line above them (at the top: right before the first shown line;
/// with no shown line at all: at the end). '\r' at line ends is ignored and never returned.
std::vector<std::string> merge_filtered_edit(const std::vector<std::string>& lines, const std::vector<std::size_t>& shown,
                                             const std::vector<std::string>& edited);

// ---- log files ----

enum class LogLevel { None, Error, Warning, Debug };
/// A log line's level: the first of the level words in it, whole words, case ignored (error, err, fatal, critical,
/// crit, severe, panic, alert, emerg, exception; warning, warn; debug, trace, dbg, verbose).
LogLevel log_level(std::string_view line);
/// The levels the preview's level box offers, most severe first.
enum class Severity { Fatal, Error, Warning, Info, Debug, Trace };
/// A log line's own level: the first of the level words in it, whole words, case ignored (fatal, critical, crit,
/// panic, alert, emerg, emergency; error, err, severe, exception; warning, warn; info, notice; debug, dbg, verbose;
/// trace). nullopt: the line names no level (a stack trace's lines, a message's next lines).
std::optional<Severity> log_severity(std::string_view line);
/// The indexes of the lines a level box set to `level` shows: the lines at exactly that level. A line without a level
/// of its own, and an indented line (a stack trace's "\tat com.info.Main"), goes with the line above it; lines before
/// the first line with a level show only for nullopt (All), which shows every line. The empty part after a final line
/// end is never a line.
std::vector<std::size_t> lines_at_level(const std::vector<std::string>& lines, std::optional<Severity> level);

/// Log files by name: "*.log" and rotated ones ("*.log.1"), case ignored.
bool is_log(std::string_view file_name);

// ---- very long lines ----

/// Laying out one line of 20 MB (a minified JSON file) holds up the window for seconds: such lines show their start.
/// Every line shows at least LINE_ALWAYS characters, and all long lines together LONG_LINES_BUDGET more.
inline constexpr std::size_t LINE_ALWAYS = 10'000;
inline constexpr std::size_t LONG_LINES_BUDGET = 100'000;

/// `text` (UTF-16, as the text view takes it) with its too long lines cut off, each ending in a note that says how
/// long it is; nullopt when no line is too long. The number of lines stays the same.
std::optional<std::u16string> cut_long_lines(std::u16string_view text, std::size_t always = LINE_ALWAYS,
                                             std::size_t budget = LONG_LINES_BUDGET);

// ---- the quick edit ----

/// Why a text can't be edited in the preview, or nullopt when it can: only part of the file was read, or its
/// lines end in more than one way (a save would change lines nobody edited).
std::optional<std::string> edit_refusal(std::string_view loaded, bool truncated);

/// The bytes to write for `edited` (UTF-8 with '\n' line ends, as the editor gives them; "\r\n" is taken too) in
/// place of a file that now holds `on_disk` and must still read as `loaded` (the text the edit started from). The
/// file keeps its encoding (UTF-8, with its byte order mark if it had one, or Latin-1) and its line ends ("\r\n" or
/// '\n'). Throws std::runtime_error with the reason: the file changed since it was opened, a character Latin-1
/// can't hold, or edit_refusal's.
std::vector<std::uint8_t> encode_edit(std::span<const std::uint8_t> on_disk, std::string_view loaded,
                                      std::string_view edited);

// ---- Tab and Shift+Tab while editing (asked for 2026-12-07) ----

/// The indentation one Tab adds in `text`: the file's own (a tab, or its step of spaces). JSON, XML, YAML and
/// .properties go by text_check::indent_of (2 spaces when nothing is indented: YAML can't hold tabs); any other text
/// with no indented lines gets a tab.
std::string edit_indent(std::string_view text, std::optional<text_check::Kind> kind);

/// What Tab inserts at `column` (characters from the line's start) with that indentation: a tab, or the spaces to
/// the next multiple of the step.
std::string indent_at(std::size_t column, std::string_view indent);

/// How many characters at the start of `line` Shift+Tab removes: a leading tab, or up to one step of spaces (fewer
/// when the line has fewer); 0 when it doesn't start with white space.
std::size_t outdent_width(std::string_view line, std::string_view indent);

}  // namespace fileem::preview
