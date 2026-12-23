// PreviewPane's text: finding, the line filter and the log levels, colours, the checks and formatting, the quick edit.
#include "ui/preview_pane.h"

#include <QFrame>
#include <QKeyEvent>
#include <QMenu>
#include <QSignalBlocker>
#include <QTextBlock>
#include <QTextCursor>
#include <QTextLayout>
#include <algorithm>
#include <iterator>
#include <utility>

#include "core/file_types.h"
#include "core/preview_lines.h"
#include "core/syntax.h"
#include "core/text_check.h"
#include "ui/archive_view.h"
#include "ui/dialogs.h"
#include "ui/mdi.h"
#include "ui/qt_text.h"
#include "ui/rendered_view.h"
#include "ui/text_highlighter.h"

namespace fileem::ui {

bool PreviewPane::find_open() const {
    return !find_bar_->isHidden();
}

void PreviewPane::set_find_open(bool open) {
    open = open && content_ == Content::Text;
    find_wanted_ = open;
    const bool had_focus = find_field_->hasFocus();
    show_find_bar(open);
    if (open) {
        // the floating preview hands the activation back to the main window: typing needs it here
        find_field_->window()->activateWindow();
        find_field_->setFocus(Qt::ShortcutFocusReason);
        find_field_->selectAll();
    } else if (had_focus) {
        text_->setFocus(Qt::OtherFocusReason);
    }
}

void PreviewPane::show_find_bar(bool show) {
    {
        const QSignalBlocker quiet(find_button_);
        find_button_->setChecked(show);
    }
    if (show == find_open() && !show) {
        return;
    }
    find_bar_->setVisible(show);
    if (show) {
        find(find_field_->text());
    } else {
        matches_.clear();
        current_match_ = -1;
        mark_matches();  // the check's mark stays
    }
}

QString PreviewPane::markdown_text() const {
    return content_ == Content::Markdown ? markdown_view_->toPlainText() : QString();
}

void PreviewPane::find(const QString& term) {
    matches_.clear();
    current_match_ = -1;
    if (content_ == Content::Text && !term.isEmpty()) {
        collect_matches(term);
    }
    mark_matches();
    if (!matches_.empty()) {
        // the first match at or after the cursor's start, else the first one
        const int from = text_->textCursor().selectionStart();
        int index = 0;
        for (std::size_t i = 0; i < matches_.size(); ++i) {
            if (matches_[i].first >= from) {
                index = static_cast<int>(i);
                break;
            }
        }
        select_match(index);
    } else {
        QTextCursor c = text_->textCursor();
        c.clearSelection();
        text_->setTextCursor(c);
        select_match(-1);
    }
}

void PreviewPane::find_next(bool backward) {
    if (matches_.empty()) {
        return;
    }
    const int n = static_cast<int>(matches_.size());
    select_match(((current_match_ + (backward ? -1 : 1)) % n + n) % n);
}

void PreviewPane::mark_matches() {
    QList<QTextEdit::ExtraSelection> marks;
    // the check's problem line (only where the view shows the whole text: its line numbers are the text's)
    if (checked_ && check_problem_ && !view_filtered_ && content_ == Content::Text) {
        const QTextBlock block = text_->document()->findBlockByNumber(static_cast<int>(check_problem_->line) - 1);
        if (block.isValid()) {
            QTextEdit::ExtraSelection mark;
            mark.cursor = QTextCursor(block);
            QColor red = mdi::color("log-error");
            red.setAlpha(45);
            mark.format.setBackground(red);
            mark.format.setProperty(QTextFormat::FullWidthSelection, true);
            marks.append(mark);
        }
    }
    QColor colour = palette().color(QPalette::Highlight);
    colour.setAlpha(90);
    for (const auto& [at, length] : matches_) {
        QTextEdit::ExtraSelection mark;
        mark.cursor = QTextCursor(text_->document());
        mark.cursor.setPosition(at);
        mark.cursor.setPosition(at + length, QTextCursor::KeepAnchor);
        mark.format.setBackground(colour);
        marks.append(mark);
    }
    text_->setExtraSelections(marks);
}

void PreviewPane::select_match(int index) {
    current_match_ = index;
    if (index >= 0) {
        QTextCursor c(text_->document());
        c.setPosition(matches_[static_cast<std::size_t>(index)].first);
        c.setPosition(matches_[static_cast<std::size_t>(index)].first + matches_[static_cast<std::size_t>(index)].second,
                      QTextCursor::KeepAnchor);
        text_->setTextCursor(c);
        text_->ensureCursorVisible();
    }
    select_match_count();
}

void PreviewPane::select_match_count() {
    const bool term = !find_field_->text().isEmpty();
    find_count_->setText(!term ? QString()
                         : matches_.empty() ? QStringLiteral("No matches")
                                            : QStringLiteral("%1 of %2").arg(current_match_ + 1).arg(matches_.size()));
}

QString PreviewPane::selected_text() const {
    return text_->textCursor().selectedText();
}

// ---- the line filter ----

bool PreviewPane::line_filter_open() const {
    return !line_filter_bar_->isHidden();
}

bool PreviewPane::line_filtered() const {
    return line_filter_open() && !line_filter_field_->text().isEmpty();
}

void PreviewPane::set_line_filter_open(bool open) {
    open = open && content_ == Content::Text;
    line_filter_wanted_ = open;
    const bool had_focus = line_filter_field_->hasFocus();
    show_line_filter_bar(open);
    if (open) {
        line_filter_field_->window()->activateWindow();  // the floating preview hands the activation back
        line_filter_field_->setFocus(Qt::ShortcutFocusReason);
        line_filter_field_->selectAll();
    } else if (had_focus) {
        text_->setFocus(Qt::OtherFocusReason);
    }
    update_image_tools();
}

void PreviewPane::show_line_filter_bar(bool show) {
    if (show == line_filter_open()) {
        return;
    }
    line_filter_bar_->setVisible(show);
    if (content_ == Content::Text) {
        apply_line_filter();
    }
}

void PreviewPane::set_line_filter(const QString& pattern) {
    line_filter_field_->setText(pattern);  // textChanged applies it
}

QString PreviewPane::line_filter_count() const {
    return line_filter_count_->text();
}

/// What the text view shows of `text`: all of it, or with its very long lines cut off (view_cut_).
QString PreviewPane::view_of(const QString& text) {
    auto cut = preview::cut_long_lines({reinterpret_cast<const char16_t*>(text.utf16()), static_cast<std::size_t>(text.size())});
    view_cut_ = cut.has_value();
    view_text_ = cut ? QString::fromStdU16String(*cut) : QString();
    return cut ? view_text_ : text;
}

QTextBrowser* PreviewPane::markdown_view() const {
    return markdown_view_;
}

QString PreviewPane::current_text() const {
    if (view_cut_) {
        return working_;  // never edited: the view doesn't hold all of it
    }
    // the raw text: toPlainText would turn non-breaking spaces into spaces in lines nobody touched
    QString raw = text_->document()->toRawText();
    raw.replace(QChar::ParagraphSeparator, QLatin1Char('\n'));
    if (!view_filtered_) {
        return raw;
    }
    // filtered: the view's lines go back among the hidden ones (core/preview_lines merge_filtered_edit)
    // an empty view holds no lines (not one empty line)
    const auto edited = raw.isEmpty() ? std::vector<std::string>{} : preview::split_lines(raw.toStdString());
    const auto merged = preview::merge_filtered_edit(view_lines_, view_shown_, edited);
    return QString::fromStdString(preview::join_lines(merged));
}

void PreviewPane::apply_line_filter() {
    if (content_ != Content::Text) {
        return;
    }
    // while editing, the edits so far become the whole text the new view is made from
    const QString base = editing_ ? current_text() : formatted_view_ ? formatted_text_ : full_text_;
    working_ = base;
    QString shown = base;
    QString count;
    QString level_count;
    const bool by_text = line_filtered();
    const bool by_level = log_file_ && log_level_.has_value();
    view_filtered_ = by_text || by_level;
    view_lines_.clear();
    view_shown_.clear();
    if (view_filtered_) {
        view_lines_ = preview::split_lines(base.toStdString());
        if (by_level) {
            // the levels come from the whole text: a hidden line's level still carries over to the lines below it
            view_shown_ = preview::lines_at_level(view_lines_, log_level_);
            level_count = QStringLiteral("%1 of %2 lines").arg(view_shown_.size()).arg(preview::line_count(view_lines_));
        }
        if (by_text) {
            const auto matching =
                preview::matching_lines(view_lines_, preview::LineMatcher(line_filter_field_->text().toStdString()));
            if (by_level) {
                std::vector<std::size_t> both;
                std::set_intersection(view_shown_.begin(), view_shown_.end(), matching.begin(), matching.end(),
                                      std::back_inserter(both));
                view_shown_ = std::move(both);
            } else {
                view_shown_ = matching;
            }
        }
        std::vector<std::string> lines;
        lines.reserve(view_shown_.size());
        for (const std::size_t i : view_shown_) {
            lines.push_back(view_lines_[i]);
        }
        shown = QString::fromStdString(preview::join_lines(lines));
        count = QStringLiteral("%1 of %2 lines").arg(view_shown_.size()).arg(preview::line_count(view_lines_));
    }
    line_filter_count_->setText(by_text ? count : QString());
    log_level_count_->setText(level_count);
    if (editing_) {
        view_cut_ = false;  // an edit is made from the view: that holds everything
        view_text_.clear();
    } else {
        shown = view_of(shown);
    }
    if (text_->toPlainText() != shown || text_->document()->isEmpty()) {
        text_->setPlainText(shown);
    }
    // what is unsaved now lives in working_ (the view was made again from it)
    text_->document()->setModified(false);
    if (find_open()) {
        find(find_field_->text());  // the matches of what shows now
    }
    update_image_tools();
}

// ---- log colours ----

void PreviewPane::update_highlighter() {
    highlighter_->configure(colours_, log_file_, log_file_ ? nullptr : language_);
    update_image_tools();
}

void PreviewPane::set_log_file(bool log) {
    const bool was = log_file_;
    log_file_ = log;
    update_highlighter();
    if (was != log && log_level_ && content_ == Content::Text) {
        apply_line_filter();  // the level box takes effect (or no longer) for this file
    }
}

void PreviewPane::set_log_level(std::optional<preview::Severity> level) {
    {
        const QSignalBlocker quiet(log_level_box_);
        log_level_box_->setCurrentIndex(level ? static_cast<int>(*level) + 1 : 0);
    }
    if (level == log_level_) {
        return;
    }
    log_level_ = level;
    if (content_ == Content::Text && log_file_) {
        apply_line_filter();
    }
}

QString PreviewPane::log_level_count() const {
    return log_level_count_->text();
}

// ---- checking and formatting ----

void PreviewPane::set_check_kind(std::optional<text_check::Kind> kind) {
    check_kind_ = kind;
    check_problem_.reset();
    checked_ = false;
    format_note_.clear();
    update_image_tools();
    update_check_bar();
    mark_matches();
    schedule_check(0);
}

void PreviewPane::schedule_check(int delay_ms) {
    if (!check_kind_ || content_ != Content::Text) {
        return;
    }
    check_pending_ = true;
    check_timer_.start(delay_ms);
}

void PreviewPane::run_check() {
    if (!jobs_ || !check_kind_ || content_ != Content::Text) {
        check_pending_ = false;
        return;
    }
    // the job gets copies: the kind and the whole text, whatever the filter shows
    const text_check::Kind kind = *check_kind_;
    const std::string text = current_text().toStdString();
    const std::uint64_t generation = ++check_generation_;
    check_job_.cancel();
    check_job_ = jobs_->io([kind, text](std::stop_token) { return text_check::check(kind, text); },
                           [this, generation](std::optional<text_check::Problem> problem) {
                               if (generation != check_generation_) {
                                   return;
                               }
                               check_problem_ = std::move(problem);
                               checked_ = true;
                               check_pending_ = check_timer_.isActive();
                               update_check_bar();
                               mark_matches();
                           });
}

QString PreviewPane::check_text() const {
    return check_bar_->isHidden() ? QString() : check_plain_;
}

void PreviewPane::update_check_bar() {
    if (!check_kind_ || content_ != Content::Text) {
        check_bar_->hide();
        check_label_->clear();
        check_plain_.clear();
        return;
    }
    const QString kind = QString::fromLatin1(text_check::name(*check_kind_));
    const QString muted = palette().color(QPalette::PlaceholderText).name();
    QString html;
    if (!checked_) {
        check_plain_ = QStringLiteral("Checking %1\u2026").arg(kind);
        html = QStringLiteral("<span style='color:%1'>%2</span>").arg(muted, check_plain_.toHtmlEscaped());
    } else if (check_problem_) {
        const QString where =
            QStringLiteral("Line %1, column %2").arg(check_problem_->line).arg(check_problem_->column);
        const QString message = qstr(check_problem_->message);
        check_plain_ = where + QStringLiteral(": ") + message;
        const QString red = mdi::color("log-error").name();
        html = QStringLiteral("<span style='color:%1'><a href='#problem' style='color:%1'>%2</a>: %3</span>")
                   .arg(red, where, message.toHtmlEscaped());
    } else {
        check_plain_ = QStringLiteral("\u2713 Valid %1").arg(kind);
        html = QStringLiteral("<span style='color:%1'>%2</span>").arg(muted, check_plain_.toHtmlEscaped());
    }
    if (!format_note_.isEmpty()) {
        check_plain_ += QStringLiteral("  \u00b7  ") + format_note_;
        html += QStringLiteral("<span style='color:%1'>&nbsp;&nbsp;\u00b7&nbsp;&nbsp;%2</span>")
                    .arg(muted, format_note_.toHtmlEscaped());
    }
    check_label_->setText(html);
    check_bar_->show();
}

void PreviewPane::go_to_problem() {
    if (!check_problem_ || view_filtered_ || content_ != Content::Text) {
        return;
    }
    const QTextBlock block = text_->document()->findBlockByNumber(static_cast<int>(check_problem_->line) - 1);
    if (!block.isValid()) {
        return;
    }
    QTextCursor c(block);
    c.setPosition(block.position() +
                  std::min(static_cast<int>(check_problem_->column) - 1, std::max(0, block.length() - 1)));
    text_->setTextCursor(c);
    text_->centerCursor();
    text_->setFocus(Qt::OtherFocusReason);
}

QMenu* PreviewPane::format_menu() {
    if (!format_menu_) {
        format_menu_ = new QMenu(this);
        format_menu_->setObjectName(QStringLiteral("preview-format-menu"));
        format_menu_->setToolTipsVisible(true);
        connect(format_menu_, &QMenu::aboutToShow, this, [this] { format_menu(); });
    }
    format_menu_->clear();
    const auto add = [this](const QString& text, const QString& id, FormatAction action) {
        QAction* a = format_menu_->addAction(text);
        a->setObjectName(id);
        connect(a, &QAction::triggered, this, [this, action] { format_text(action); });
        return a;
    };
    if (editing_) {
        add(QStringLiteral("Format the text being edited"), QStringLiteral("format-edit"), FormatAction::Edit)
            ->setToolTip(QStringLiteral("Ctrl+Z undoes it; Save keeps it"));
    } else {
        QAction* view = add(QStringLiteral("Formatted view"), QStringLiteral("format-view"), FormatAction::View);
        view->setCheckable(true);
        view->setChecked(formatted_view_);
        view->setToolTip(QStringLiteral("Shows the file formatted; the file is not changed"));
        QAction* save = add(QStringLiteral("Format and save"), QStringLiteral("format-save"), FormatAction::Save);
        save->setEnabled(editable_ && !view_cut_);
        save->setToolTip(editable_ ? QStringLiteral("Formats the file and saves it")
                                   : (edit_why_not_.isEmpty() ? QStringLiteral("This file can't be changed here")
                                                              : edit_why_not_));
    }
    return format_menu_;
}

void PreviewPane::format_text(FormatAction action) {
    if (!jobs_ || !check_kind_ || content_ != Content::Text || view_filtered_ || saving_text_) {
        return;
    }
    if (action == FormatAction::View && formatted_view_) {
        leave_formatted_view();
        return;
    }
    if ((action == FormatAction::Edit) != editing_ || (action == FormatAction::Save && (!editable_ || view_cut_))) {
        return;
    }
    const QString base = action == FormatAction::Edit ? current_text() : full_text_;
    const text_check::Kind kind = *check_kind_;
    const std::string text = base.toStdString();
    const std::uint64_t generation = ++format_generation_;
    format_job_.cancel();
    format_note_ = QStringLiteral("Formatting\u2026");
    update_check_bar();
    format_job_ = jobs_->io([kind, text](std::stop_token) { return text_check::format(kind, text); },
                            [this, generation, action, base](text_check::Formatted result) {
                                if (generation == format_generation_) {
                                    apply_format(action, base, result);
                                }
                            });
}

void PreviewPane::apply_format(FormatAction action, const QString& base, const text_check::Formatted& result) {
    format_note_.clear();
    // the text changed while formatting: the result is for a text that no longer shows
    const bool changed = action == FormatAction::Edit ? (!editing_ || current_text() != base)
                                                      : (editing_ || full_text_ != base || view_filtered_);
    if (changed) {
        update_check_bar();
        return;
    }
    if (!result.ok()) {
        format_note_ = QStringLiteral("Not formatted: ") + qstr(result.problem ? result.problem->message : "");
        update_check_bar();
        return;
    }
    const QString formatted = QString::fromStdString(*result.text);
    QString plain = base;  // a file with \r\n line ends keeps them in its text; formatting gives '\n'
    plain.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    if (formatted == plain) {
        format_note_ = QStringLiteral("Already formatted");
        update_check_bar();
        return;
    }
    const auto replace_all = [this, &formatted] {
        QTextCursor c(text_->document());  // one step to undo
        c.beginEditBlock();
        c.select(QTextCursor::Document);
        c.insertText(formatted);
        c.endEditBlock();
    };
    switch (action) {
        case FormatAction::View:
            formatted_view_ = true;
            formatted_text_ = formatted;
            apply_line_filter();
            format_note_ = QStringLiteral("Formatted view: the file is unchanged");
            schedule_check(0);
            break;
        case FormatAction::Edit:
            replace_all();
            format_note_ = QStringLiteral("Formatted (Ctrl+Z undoes it)");
            break;
        case FormatAction::Save:
            start_edit();
            if (!editing_) {
                break;
            }
            replace_all();
            format_note_ = QStringLiteral("Formatted");
            emit text_save_clicked(edited_text());  // the quick edit's save: checked against the file, in one step
            break;
    }
    update_check_bar();
    update_image_tools();
}

void PreviewPane::leave_formatted_view() {
    if (!formatted_view_) {
        return;
    }
    formatted_view_ = false;
    formatted_text_.clear();
    format_note_.clear();
    apply_line_filter();
    schedule_check(0);
    update_check_bar();
}

void PreviewPane::set_language(const syntax::Language* language) {
    language_ = language;
    update_highlighter();
}

void PreviewPane::set_colours(bool on) {
    colours_ = on;
    update_highlighter();
}

QColor PreviewPane::colour_at(int line, int column) const {
    const QTextBlock block = text_->document()->findBlockByNumber(line);
    if (!block.isValid() || block.layout() == nullptr) {
        return {};
    }
    for (const QTextLayout::FormatRange& r : block.layout()->formats()) {
        if (column >= r.start && column < r.start + r.length && r.format.hasProperty(QTextFormat::ForegroundBrush)) {
            return r.format.foreground().color();
        }
    }
    return {};
}

QColor PreviewPane::line_colour(int line) const {
    const QTextBlock block = text_->document()->findBlockByNumber(line);
    if (!block.isValid() || block.layout() == nullptr) {
        return {};
    }
    for (const QTextLayout::FormatRange& r : block.layout()->formats()) {
        if (r.start == 0 && r.format.hasProperty(QTextFormat::ForegroundBrush)) {
            return r.format.foreground().color();
        }
    }
    return {};
}

// ---- the quick edit ----

void PreviewPane::set_editable(bool editable, const QString& why_not) {
    editable_ = editable;
    edit_why_not_ = why_not;
    update_image_tools();
}

void PreviewPane::start_edit() {
    if (content_ != Content::Text || !editable_ || view_cut_ || editing_) {
        return;
    }
    editing_ = true;  // also while filtered: the save merges the shown lines back into the whole text
    // from the formatted view the edit starts with the formatting as its change (Save keeps it)
    working_ = formatted_view_ ? formatted_text_ : full_text_;
    formatted_view_ = false;
    format_note_.clear();
    edit_indent_ = preview::edit_indent(working_.toStdString(), check_kind_);
    text_->setReadOnly(false);
    show_edit_look();
    text_->document()->setModified(false);
    text_->window()->activateWindow();  // typing needs the window (the floating preview hands it back otherwise)
    text_->setFocus(Qt::OtherFocusReason);
    update_image_tools();
}

void PreviewPane::show_edit_look() {
    // the theme draws an edited text's border red (`QPlainTextEdit[editing="true"]`); a property change needs a polish
    if (text_->property("editing").toBool() == editing_) {
        return;
    }
    text_->setProperty("editing", editing_);
    text_->style()->unpolish(text_);
    text_->style()->polish(text_);
    // Classic draws no frame round the text, so the red border needs one while editing (the theme sheets draw theirs);
    // set after the polish, which the frame's width is measured with
    text_->setFrameShape(editing_ ? QFrame::StyledPanel : QFrame::NoFrame);
    text_->update();
}

bool PreviewPane::has_unsaved_edits() const {
    return editing_ && (text_->document()->isModified() || working_ != full_text_);
}

QString PreviewPane::edited_text() const {
    return current_text();  // always the whole text, whatever the filter shows
}

void PreviewPane::cancel_edit() {
    if (!editing_ || saving_text_) {
        return;
    }
    if (!has_unsaved_edits()) {
        discard_edit();
        return;
    }
    dialogs::confirm(window(), "Discard changes",
                     "Discard your changes to " + title_->text().toStdString() + "?", "Discard",
                     [self = QPointer<PreviewPane>(this)] {
                         if (self) {
                             self->discard_edit();
                         }
                     });
}

void PreviewPane::discard_edit() {
    if (!editing_) {
        return;
    }
    editing_ = false;
    saving_text_ = false;
    text_->setReadOnly(true);
    show_edit_look();
    working_ = full_text_;
    apply_line_filter();  // the file's text again, filtered as before
    update_image_tools();
    schedule_check(0);
    emit edit_ended();
}

void PreviewPane::set_saving_text(bool saving) {
    saving_text_ = saving;
    text_->setReadOnly(!editing_ || saving);
    update_image_tools();
}

void PreviewPane::finish_edit(const QString& saved) {
    full_text_ = saved;
    working_ = saved;
    editing_ = false;
    saving_text_ = false;
    text_->setReadOnly(true);
    show_edit_look();
    if (markdown_) {
        markdown_view_->show_markdown(saved);
    }
    apply_line_filter();
    update_image_tools();
    schedule_check(0);
    emit edit_ended();
}

void PreviewPane::append_text(const QString& more, qsizetype drop) {
    if ((content_ != Content::Text && content_ != Content::Markdown) || editing_) {
        return;
    }
    if (formatted_view_) {
        leave_formatted_view();  // it was made from part of the file
    }
    schedule_check(300);  // the whole text again once the pieces stop coming
    const qsizetype before = full_text_.size();
    drop = std::clamp<qsizetype>(drop, 0, before);
    full_text_.chop(drop);
    full_text_ += more;
    working_ = full_text_;
    if (markdown_ && !document_ && before <= RenderedView::MAX_RENDERED) {  // else its start shows already
        QScrollBar* bar = markdown_view_->verticalScrollBar();
        const int at = bar->value();
        markdown_view_->show_markdown(full_text_);
        bar->setValue(at);
    }
    // what the reader sees stays put
    const int h = text_->horizontalScrollBar()->value();
    const int v = text_->verticalScrollBar()->value();
    const int anchor = text_->textCursor().anchor();
    const int position = text_->textCursor().position();
    const int match = current_match_;
    if (view_filtered_) {
        apply_line_filter();  // the new lines that match join the view
    } else {
        // what shows now and what is to show are the same up to `same`: only what follows is replaced
        const QString old_view = view_cut_ ? view_text_ : QString();
        const qsizetype old_size = view_cut_ ? old_view.size() : before;
        const QString view = view_of(full_text_);
        const auto common = [&view](const QString& other) {
            return static_cast<qsizetype>(std::mismatch(view.cbegin(), view.cend(), other.cbegin(), other.cend()).first -
                                          view.cbegin());
        };
        const qsizetype same = !old_view.isEmpty() ? common(old_view)
                               : view_cut_         ? std::min(common(full_text_), before - drop)
                                                   : before - drop;
        QTextDocument* doc = text_->document();
        const bool undo = doc->isUndoRedoEnabled();
        doc->setUndoRedoEnabled(false);  // nobody undoes reading
        QTextCursor end(doc);
        end.movePosition(QTextCursor::End);
        if (old_size > same) {
            end.movePosition(QTextCursor::Left, QTextCursor::KeepAnchor, static_cast<int>(old_size - same));
        }
        end.insertText(view.mid(same));  // replaces the note
        doc->setUndoRedoEnabled(undo);
        doc->setModified(false);
        if (find_open()) {
            refresh_matches();
        }
    }
    const int last = text_->document()->characterCount() - 1;
    QTextCursor c(text_->document());
    c.setPosition(std::clamp(anchor, 0, last));
    c.setPosition(std::clamp(position, 0, last), QTextCursor::KeepAnchor);
    text_->setTextCursor(c);
    if (match >= 0 && match < static_cast<int>(matches_.size())) {
        current_match_ = match;
        select_match_count();
    }
    text_->horizontalScrollBar()->setValue(h);
    text_->verticalScrollBar()->setValue(v);
}

void PreviewPane::collect_matches(const QString& term) {
    constexpr std::size_t MAX_MATCHES = 10000;
    const QString all = text_->toPlainText();
    for (qsizetype at = all.indexOf(term, 0, Qt::CaseInsensitive); at >= 0 && matches_.size() < MAX_MATCHES;
         at = all.indexOf(term, at + term.size(), Qt::CaseInsensitive)) {
        matches_.emplace_back(static_cast<int>(at), static_cast<int>(term.size()));
    }
}

void PreviewPane::refresh_matches() {
    const QString term = find_field_->text();
    matches_.clear();
    if (!term.isEmpty()) {
        collect_matches(term);
    }
    if (current_match_ >= static_cast<int>(matches_.size())) {
        current_match_ = -1;
    }
    mark_matches();
    select_match_count();
}

void PreviewPane::reset_text_file() {
    if (archive_view_ != nullptr) {
        archive_view_->clear();  // an archive's tree goes with whatever shows next (show_archive fills it again)
    }
    view_as_offered_ = false;
    view_as_java_ = false;
    view_as_ = preview::ViewAs::Auto;
    const bool was_editing = editing_;
    editing_ = false;
    saving_text_ = false;
    editable_ = false;
    edit_why_not_.clear();
    log_file_ = false;
    language_ = nullptr;
    full_text_.clear();
    working_.clear();
    view_filtered_ = false;
    view_cut_ = false;
    view_text_.clear();
    view_lines_.clear();
    view_shown_.clear();
    text_->setReadOnly(true);
    show_edit_look();
    text_->document()->setModified(false);
    highlighter_->configure(false, false, nullptr);
    // checking and formatting belong to the file they were for
    check_timer_.stop();
    check_job_.cancel();
    format_job_.cancel();
    ++check_generation_;
    ++format_generation_;
    check_kind_.reset();
    check_problem_.reset();
    checked_ = false;
    format_note_.clear();
    formatted_view_ = false;
    formatted_text_.clear();
    check_bar_->hide();
    if (was_editing) {
        emit edit_ended();
    }
}

/// Tab or Shift+Tab with no other modifier (Ctrl+Tab stays the window's).
bool PreviewPane::is_indent_key(const QKeyEvent& k) {
    const auto others = k.modifiers() & ~Qt::KeyboardModifiers(Qt::ShiftModifier | Qt::KeypadModifier);
    return (k.key() == Qt::Key_Tab || k.key() == Qt::Key_Backtab) && others == Qt::NoModifier;
}

void PreviewPane::indent_edit(bool back) {
    QTextDocument* doc = text_->document();
    QTextCursor c = text_->textCursor();
    const std::string& indent = edit_indent_;
    QTextBlock first = doc->findBlock(c.selectionStart());
    QTextBlock last = doc->findBlock(c.selectionEnd());
    if (c.hasSelection() && last != first && c.selectionEnd() == last.position()) {
        last = last.previous();  // a selection that ends at a line's start leaves that line alone
    }
    if (!back && first == last && !(c.hasSelection() && c.selectionStart() == first.position() &&
                                     c.selectionEnd() >= first.position() + first.length() - 1)) {
        // within a line: the indentation at the cursor (it replaces a selection, like typing)
        c.insertText(QString::fromStdString(preview::indent_at(
            static_cast<std::size_t>(c.selectionStart() - first.position()), indent)));
        text_->setTextCursor(c);
        return;
    }
    QTextCursor edit(doc);
    edit.beginEditBlock();  // one step to undo
    for (QTextBlock b = first; b.isValid(); b = b.next()) {
        const QString line = b.text();
        if (back) {
            const auto n = static_cast<int>(preview::outdent_width(line.left(8).toStdString(), indent));
            if (n > 0) {
                edit.setPosition(b.position());
                edit.setPosition(b.position() + n, QTextCursor::KeepAnchor);
                edit.removeSelectedText();
            }
        } else if (!line.trimmed().isEmpty()) {  // empty lines get no trailing white space
            edit.setPosition(b.position());
            edit.insertText(QString::fromStdString(indent));
        }
        if (b == last) {
            break;
        }
    }
    edit.endEditBlock();
    // the lines stay selected, so another Tab or Shift+Tab moves them again
    if (first != last || c.hasSelection()) {
        QTextCursor selected(doc);
        selected.setPosition(first.position());
        selected.setPosition(last.position() + last.length() - 1, QTextCursor::KeepAnchor);
        text_->setTextCursor(selected);
    }
}

}  // namespace fileem::ui
