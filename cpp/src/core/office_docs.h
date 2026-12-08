#pragma once
// PowerPoint (.pptx) and Excel (.xlsx) files for the preview (C++ only, asked for 2026-12-08): their text as HTML
// for the rich text view and as plain text, like core/docx for Word. A presentation shows slide by slide in the
// presentation's order (ppt/presentation.xml and its relationships), each slide's title as a heading and its other
// text as paragraphs, tables as tables; a workbook shows sheet by sheet (xl/workbook.xml), each as a table with the
// cells at their columns, shared strings and inline strings resolved, numbers as written in the file. Toolkit-free:
// the caller reads the package's parts through docx::ReadPart. Bounded for hostile files: parts are read up to
// docx::MAX_PART_BYTES, at most MAX_SLIDES slides, MAX_SHEETS sheets and MAX_ROWS rows / MAX_COLUMNS columns per
// sheet are shown, and the text stops at docx::MAX_TEXT_BYTES; `truncated` says when something was left out.

#include "core/docx.h"

#include <optional>
#include <string>
#include <string_view>

namespace fileem::office_docs {

inline constexpr std::size_t MAX_SLIDES = 1000;
inline constexpr std::size_t MAX_SHEETS = 100;
inline constexpr std::size_t MAX_ROWS = 2000;
inline constexpr std::size_t MAX_COLUMNS = 100;

/// The presentation, or nullopt when the package has no ppt/presentation.xml.
std::optional<docx::Document> read_pptx(const docx::ReadPart& read_part);
/// The workbook, or nullopt when the package has no xl/workbook.xml.
std::optional<docx::Document> read_xlsx(const docx::ReadPart& read_part);

/// PowerPoint's open XML formats by extension (lower case): pptx, pptm, ppsx, ppsm, potx, potm.
bool is_pptx(std::string_view extension);
/// Excel's open XML formats by extension (lower case): xlsx, xlsm, xltx, xltm.
bool is_xlsx(std::string_view extension);

/// The column index of a cell reference's letters ("A1" -> 0, "AB7" -> 27), nullopt when it has none or is out of
/// Excel's range (XFD).
std::optional<std::size_t> column_of(std::string_view cell_ref);

/// A package part's relationship target resolved against the part's folder ("ppt/" + "slides/slide1.xml",
/// "xl/" + "/xl/worksheets/sheet1.xml" is absolute, "../media/x" goes up). Empty when it would leave the package.
std::string resolve_target(std::string_view folder, std::string_view target);

}  // namespace fileem::office_docs
