#pragma once
// The preview's content: a header with the file name, the dock
// and close buttons, the shown thing (a message, a picture in a scroll area, or text, or a video's
// frames with its player bar) and the tools row
// (zoom, turning, saving, the image information; dragging the picture pans it). It knows nothing about loading: PreviewWindow shows what it loaded here. The same widget lives in
// the preview window and, docked, in the main window's splitter.

#include "core/file_types.h"

#include <QByteArray>
#include <QComboBox>
#include <QImage>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPoint>
#include <QPointer>
#include <QScrollArea>
#include <QScrollBar>
#include <QStackedWidget>
#include <QTimer>
#include <QTextBrowser>
#include <QToolButton>
#include <QUrl>
#include <QWidget>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "core/archive_tree.h"
#include "core/jobs.h"
#include "core/preview_lines.h"
#include "core/preview_text.h"
#include "core/text_check.h"
#include "ui/mdi.h"

namespace fileem::syntax {
struct Language;
}

namespace fileem::ui {

class RenderedView;

class ImageCanvas;
class ArchiveView;
class MovingPicture;
class TextHighlighter;
class ModelView;
class VideoView;
class AudioView;
}  // namespace fileem::ui

namespace fileem::model3mf {
struct Scene;
}

namespace fileem::tracker {
class Module;
}

namespace fileem::sid {
class Tune;
}

class QBuffer;
class QPdfDocument;
class QPdfView;

namespace fileem::ui {

class PreviewPane : public QWidget {
    Q_OBJECT

public:
    /// Markdown: a Markdown file shown rendered (its text is still text(); the button switches to Text).
    /// Audio: a music file playing, with its tags and the visualiser.
    /// Archive: an archive's tree of folders and files (ArchiveView), its selected file previewed below it.
    enum class Content { Message, Image, Video, Audio, Pdf, Text, Model3d, Markdown, Archive };

    explicit PreviewPane(QWidget* parent = nullptr);
    /// Cancels the check and format jobs (their results would come to a pane that is gone).
    ~PreviewPane() override;

    void set_title(const QString& title);
    /// Docked: the close button shows and the dock button offers to float.
    void set_docked(bool docked);
    bool docked() const { return docked_; }

    void show_message(const QString& message);
    /// An archive's folders and files to walk through (see ArchiveView::set_tree); text() gives `text`.
    void show_archive(std::shared_ptr<const archive_tree::Tree> tree, const QString& text,
                      const QString& extract_why_not);
    ArchiveView* archive_view() const { return archive_view_; }
    /// Shows a picture fitted to the pane (never enlarged).
    void show_image(const QImage& image);
    /// The same for one that moves: `first` shows, then the frames of `file` (its bytes), with a pause button.
    void show_moving_image(const QImage& first, const QByteArray& file);
    /// (Also for tests.)
    MovingPicture* moving() const { return moving_; }
    /// Shows text at the size the last text was read at.
    void show_text(const QString& text);
    /// A Markdown file's text: rendered (the default), or as text after the button. The choice is kept
    /// for the next Markdown file.
    void show_markdown(const QString& source);
    /// A document shown as rich text (a Word, PowerPoint or Excel document's HTML, a certificate's details),
    /// with the same button to its plain text. `icon`: the button's icon (a category's, or an mdi name when not
    /// empty); `rendered_tip`: the button's tip while the text shows.
    void show_document(const QString& html, const QString& plain,
                       file_types::Category icon = file_types::Category::Word, const char* icon_name = nullptr,
                       const QString& rendered_tip = QStringLiteral("Show rendered"));
    // ---- the rest of a long text: its start shows first, the rest is added as it is read ----
    /// The next piece of the shown text, after dropping its last `drop` characters (the note that it was cut). What
    /// the reader sees stays where it is: the scroll position, the cursor, the find bar's current match.
    void append_text(const QString& more, qsizetype drop);
    /// Whether the rich text shown is a document's (not a Markdown file's).
    bool shows_document() const { return markdown_ && document_; }
    /// Rendered or as text; only while a Markdown file shows.
    void set_markdown_rendered(bool rendered);
    bool markdown_rendered() const { return markdown_rendered_; }
    /// Whether the shown text is a Markdown file's (the render button shows).
    bool shows_markdown() const { return markdown_; }
    /// The rendered Markdown (also for tests).
    QTextBrowser* markdown_view() const;

    // ---- the line filter: only the lines that match, wildcards (* ?), no regex, case ignored ----
    /// Opens the filter bar with its field focused (closing it shows every line again; the term is kept).
    void set_line_filter_open(bool open);
    bool line_filter_open() const;
    /// Shows only the lines with `pattern` (empty: all of them).
    void set_line_filter(const QString& pattern);
    QLineEdit* line_filter_field() const { return line_filter_field_; }
    /// "12 of 340 lines" while a term filters, else empty.
    QString line_filter_count() const;
    /// Whether the shown text is filtered (the bar is open with a term).
    bool line_filtered() const;

    // ---- checking and formatting (asked for 2026-12-07): JSON, XML, YAML and .properties ----
    /// The jobs the checks and formatting run in (the window's); without them nothing is checked.
    void set_jobs(Jobs* jobs) { jobs_ = jobs; }
    /// The shown text's kind (nullopt: not checked), set after show_text: it is checked at once, again shortly after
    /// each change while editing, and the check bar shows the result.
    void set_check_kind(std::optional<text_check::Kind> kind);
    std::optional<text_check::Kind> check_kind() const { return check_kind_; }
    /// The check bar's text ("Valid JSON", "Line 3, column 9: ..."), empty when it is hidden. For tests.
    QString check_text() const;
    /// The last check's problem (nullopt: valid, or not checked yet: see checked()).
    const std::optional<text_check::Problem>& check_problem() const { return check_problem_; }
    /// Whether the shown text was checked as it is now (no check waiting or under way).
    bool checked() const { return checked_ && !check_pending_; }
    /// Puts the cursor on the problem (the check bar's link).
    void go_to_problem();
    /// View: shows the file formatted without changing it (again: the file's own text). Save: formats the file and
    /// saves it through the quick edit. Edit: formats the text being edited (Ctrl+Z undoes it). Not while lines are
    /// hidden (the line filter, the level box).
    enum class FormatAction { View, Save, Edit };
    void format_text(FormatAction action);
    /// Whether the formatted view shows (the file unchanged).
    bool formatted_view() const { return formatted_view_; }
    /// The format button's menu, built for the state now (also for tests).
    QMenu* format_menu();

    // ---- the log level box: a log file shows only the lines at one level ----
    /// nullopt: All. Kept for the next log file; works together with the line filter.
    void set_log_level(std::optional<preview::Severity> level);
    std::optional<preview::Severity> log_level() const { return log_level_; }
    /// The box (shown while a log file's text shows; also for tests).
    QComboBox* log_level_box() const { return log_level_box_; }
    /// "12 of 340 lines" while the box hides lines, else empty.
    QString log_level_count() const;

    // ---- colours: log files' levels (errors red, warnings yellow, debug green) and the syntax of
    // programming languages and formats (core/syntax), with one switch ----
    /// The shown text is a log file's: its lines are coloured by level while colours() is on.
    void set_log_file(bool log);
    bool log_file() const { return log_file_; }
    /// The shown text's language (nullptr: none): coloured while colours() is on.
    void set_language(const syntax::Language* language);
    const syntax::Language* language() const { return language_; }
    /// On by default and kept for the next file.
    void set_colours(bool on);
    bool colours() const { return colours_; }
    /// The colour a line of the shown text starts with (invalid: the normal text colour). For tests.
    QColor line_colour(int line) const;
    /// The colour of the character at `column` of `line` (invalid: the normal text colour). For tests.
    QColor colour_at(int line, int column) const;

    // ---- "Show as" (asked for 2026-12-22): the same file as text, raw, JSON, ... ----
    /// The file can be shown in other ways and is now shown as `current`: the button at the bottom offers them, and under
    /// a message two buttons do ("Show as text", "Show raw"). Off again with whatever shows next. `java`: decompiled
    /// Java is one of the ways.
    void set_view_as(preview::ViewAs current, bool offered, bool java = false);
    preview::ViewAs view_as() const { return view_as_; }
    /// The button's menu, built for the state now (also for tests).
    QMenu* view_as_menu();

    // ---- the quick edit ----
    /// Whether the shown text file can be edited; `why_not` is the edit button's tooltip when it can't.
    void set_editable(bool editable, const QString& why_not = {});
    /// The text becomes editable (the edit button); Ctrl+S or Save saves, Cancel puts the file's text back.
    void start_edit();
    bool editing() const { return editing_; }
    /// Editing with changes not saved yet.
    bool has_unsaved_edits() const;
    /// The edited text, as it will be saved ('\n' line ends).
    QString edited_text() const;
    /// Cancel: asks first when there are changes, then shows the file's text again.
    void cancel_edit();
    /// Drops the edit without asking (the window decided).
    void discard_edit();
    /// A save is under way: the save and cancel buttons wait for it.
    void set_saving_text(bool saving);
    /// The edit was saved as `saved` (the file's text now): editing ends.
    void finish_edit(const QString& saved);
    /// Plays a video file on the picture canvas (its first frame shows, paused), with the player's bar under it.
    void show_video(const QUrl& file);
    /// Plays a music file: its tags, the visualiser and the player's bar; it opens paused. `name` heads it
    /// until the file's title is known.
    void show_audio(const QUrl& file, const QString& name);
    /// Plays a tracker module (read and parsed by the load job) the same way: `name` heads it when the
    /// module has no title.
    void show_module(std::unique_ptr<tracker::Module> module, const QString& name);
    /// A C64 SID tune (read and parsed by the load job), played the same way.
    void show_sid(std::unique_ptr<sid::Tune> tune, const QString& name);
    /// The music player (also for tests).
    AudioView* audio() const { return audio_; }
    /// A PDF's bytes (read off the UI thread): its pages one below the other, fitted to the width.
    void show_pdf(const QByteArray& bytes);
    /// The player (also for tests).
    VideoView* video() const { return video_; }
    /// A 3D model to turn, zoom and pan, drawn on the graphics card. The view is made on first use.
    void show_model(std::shared_ptr<const model3mf::Scene> scene);
    /// The 3D view (null until a model was shown; also for tests).
    ModelView* model_view() const { return model_view_; }

    // ---- zoom ----
    /// Image: the scale of its pixels (1 = 100%). Text: the scale of the font.
    double zoom() const { return zoom_; }
    bool fitting() const { return fitting_; }
    void zoom_by(double factor);
    void set_zoom(double zoom);
    /// Images: the whole picture in the pane, never enlarged. Text: back to the normal size.
    void fit_to_window();

    // ---- turning and the image information ----
    /// Turns the shown picture a quarter clockwise (1) or counter-clockwise (-1); only the view until it is saved.
    void rotate(int quarters);
    /// Quarter turns clockwise (0-3) the picture shows turned from the file.
    int rotation() const { return rotation_; }
    /// Whether the file can be saved turned; `why_not` is the save button's tooltip when it can't.
    void set_save_possible(bool possible, const QString& why_not = {});
    /// A save is under way: the save and turn buttons wait for it.
    void set_saving(bool saving);
    /// The picture now shows as the file is (after a save): the turn is kept as the new upright.
    void accept_rotation();
    /// The summary next to the information button and the rows of its popup (label, value); empty: none shown.
    void set_info(const QString& summary, std::vector<std::pair<QString, QString>> rows);
    QString info_summary() const;
    const std::vector<std::pair<QString, QString>>& info_rows() const { return info_rows_; }
    /// Opens the information popup over the button (the button's click); the open popup, or null.
    void show_info_popup();
    QWidget* info_popup() const { return info_popup_; }

    // ---- what it shows (also for tests) ----
    Content content() const { return content_; }
    /// The shown PDF's page count (0 while it loads or when none shows).
    int pdf_pages() const;
    QPdfView* pdf_view() const { return pdf_view_; }
    const QImage& image() const { return image_; }
    QString text() const;
    /// The rendered Markdown's text while it shows (headings and lists without their marks), else empty.
    QString markdown_text() const;
    /// The message while one shows, else empty.
    QString message() const;
    double text_point_size() const;
    /// Whether the text wraps its lines at the pane's width (the wrap button, off by default).
    bool text_wraps() const { return text_->lineWrapMode() != QPlainTextEdit::NoWrap; }

    // ---- finding in text (the magnifier button: a find bar under the text) ----
    /// Opens the find bar with its field focused (closes it when `open` is false: the marks go).
    void set_find_open(bool open);
    bool find_open() const;
    /// Marks every match of `term` (ignoring case) and selects the first one at or after the cursor.
    void find(const QString& term);
    /// The next match (or the previous one), round the end.
    void find_next(bool backward = false);
    /// How many matches the term has, and which one is selected (1-based; 0: none).
    int find_matches() const { return static_cast<int>(matches_.size()); }
    int find_current() const { return current_match_ + 1; }
    QLineEdit* find_field() const { return find_field_; }
    /// The text's selection (the current match).
    QString selected_text() const;
    QString title() const { return title_->text(); }
    /// The header and zoom buttons by object name ("preview-zoom-in", "preview-dock", ...).
    QToolButton* button(const QString& id) const;
    /// The 3D model's controls: turn, tilt, pan, the standard views; shown only for a model.
    QWidget* model_tools() const { return model_tools_; }
    /// The scroll bars of what shows (the picture's or the text's).
    QScrollBar* h_bar() const;
    QScrollBar* v_bar() const;
    /// The widget that receives the mouse and the wheel over the picture.
    QWidget* image_viewport() const;
    QSize canvas_size() const;

signals:
    /// The user wants the file shown as `view` (the window loads it again that way).
    void view_as_chosen(preview::ViewAs view);
    void dock_clicked();
    void close_clicked();
    /// Save, with the quarter turns clockwise (1-3) to keep.
    void save_clicked(int quarters);
    /// The shown video's facts changed (video()->facts()).
    void video_facts_changed();
    /// The shown video can't be played.
    void video_failed(const QString& error);
    /// The shown music file's facts changed (audio()->facts()).
    void audio_facts_changed();
    /// The shown music file can't be played.
    void audio_failed(const QString& error);
    /// Another picture of the music visualiser, or other colours, was chosen.
    void visual_changed();
    /// Save the paused video's frame as a picture.
    void save_frame_clicked();
    /// The 3D view can't draw on the graphics card: the model has to be shown as a picture.
    void model_failed();
    /// Save the edited text (Save or Ctrl+S).
    void text_save_clicked(const QString& text);
    /// The edit ended (saved, cancelled or discarded): the preview may follow the selection again.
    void edit_ended();

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
    /// Tab while editing: indents the selected lines, or inserts the indentation at the cursor; Shift+Tab (`back`)
    /// takes one step from the start of the current or selected lines. One step to undo.
    void indent_edit(bool back);
    static bool is_indent_key(const QKeyEvent& k);
    void hideEvent(QHideEvent* event) override;

private:
    /// A picture or a video's frame shows on the canvas.
    bool shows_picture() const { return content_ == Content::Image || content_ == Content::Video; }
    /// Stops and hides the video and the music player.
    void stop_media();
    /// The music player's page shows, empty, the other content gone.
    void show_audio_page();
    void release_pdf();
    void release_model();
    /// Leaves the text tools' per-file state (edit, log, filter's text) when something else shows.
    void reset_text_file();
    /// Puts the shown text (all of it, or the filtered lines) into the text view.
    void apply_line_filter();
    void schedule_check(int delay_ms);
    void run_check();
    void update_check_bar();
    void apply_format(FormatAction action, const QString& base, const text_check::Formatted& result);
    /// Leaves the formatted view (the file's own text shows again).
    void leave_formatted_view();
    /// The text's border shows whether it is being edited (red, from the theme).
    void show_edit_look();
    void show_line_filter_bar(bool show);
    /// The zoom at which the PDF's first page fills the view's width.
    double pdf_fit_zoom() const;
    void apply_zoom();
    void set_tools_enabled(bool on);
    void update_image_tools();
    void update_moving_button();
    void show_frame(const QImage& image);
    QToolButton* make_button(mdi::Name icon, const QString& tip, const QString& id);

    QLabel* title_ = nullptr;
    QToolButton* dock_ = nullptr;
    QToolButton* close_ = nullptr;
    QStackedWidget* stack_ = nullptr;
    QLabel* message_ = nullptr;
    QWidget* message_page_ = nullptr;   // the message and the buttons under it
    QWidget* message_offer_ = nullptr;
    MovingPicture* moving_ = nullptr;
    QToolButton* moving_button_ = nullptr;
    QToolButton* view_as_button_ = nullptr;
    preview::ViewAs view_as_ = preview::ViewAs::Auto;
    bool view_as_offered_ = false;
    bool view_as_java_ = false;
    QScrollArea* scroll_ = nullptr;
    ImageCanvas* canvas_ = nullptr;
    QPlainTextEdit* text_ = nullptr;
    ArchiveView* archive_view_ = nullptr;
    VideoView* video_ = nullptr;
    AudioView* audio_ = nullptr;
    ModelView* model_view_ = nullptr;
    QPdfDocument* pdf_ = nullptr;
    QPdfView* pdf_view_ = nullptr;
    QBuffer* pdf_data_ = nullptr;  // what pdf_ reads; replaced per file
    std::vector<QToolButton*> tools_;
    std::vector<QToolButton*> image_tools_;  // turning: pictures only
    QToolButton* save_ = nullptr;
    QToolButton* wrap_ = nullptr;  // text only: word wrap on or off
    QWidget* model_tools_ = nullptr;
    QToolButton* markdown_button_ = nullptr;  // Markdown files: rendered or as text
    RenderedView* markdown_view_ = nullptr;
    bool markdown_ = false;           // the shown text is a Markdown file's (or a document's: document_)
    bool document_ = false;           // the rich text is a Word document's HTML
    QString rendered_tip_ = QStringLiteral("Show rendered");  // the rendered/text button's tip while the text shows
    bool markdown_rendered_ = true;   // the choice for Markdown files, kept for the next one
    QString full_text_;               // the text file's text as on disk (the baseline of an edit)
    QString working_;                 // the whole text the view was made from (with edits made before a refilter)
    std::string edit_indent_;         // what Tab indents by while editing: the file's own indentation
    std::vector<std::string> view_lines_;   // working_'s lines while the view is filtered
    std::vector<std::size_t> view_shown_;   // which of them the view shows
    bool view_filtered_ = false;
    /// The whole text as edited: the view's text, or (filtered) the view's lines merged back into working_.
    QString current_text() const;
    QString view_of(const QString& text);
    QToolButton* line_filter_button_ = nullptr;
    QWidget* line_filter_bar_ = nullptr;
    QLineEdit* line_filter_field_ = nullptr;
    QLabel* line_filter_count_ = nullptr;
    bool line_filter_wanted_ = false;  // the filter bar is on: it shows again with the next text, until closed
    QToolButton* colours_button_ = nullptr;
    QComboBox* log_level_box_ = nullptr;
    QToolButton* format_button_ = nullptr;
    QPointer<QMenu> format_menu_;
    QWidget* check_bar_ = nullptr;
    QLabel* check_label_ = nullptr;
    Jobs* jobs_ = nullptr;
    std::optional<text_check::Kind> check_kind_;
    std::optional<text_check::Problem> check_problem_;
    bool checked_ = false;
    bool check_pending_ = false;  // a check is wanted or under way for the text as it is now
    QString check_plain_;         // the check bar's text without its markup
    QString format_note_;  // what the last format did, or why it didn't
    QTimer check_timer_;
    JobHandle check_job_;
    JobHandle format_job_;
    std::uint64_t check_generation_ = 0;
    std::uint64_t format_generation_ = 0;
    bool formatted_view_ = false;
    QString formatted_text_;
    QLabel* log_level_count_ = nullptr;
    std::optional<preview::Severity> log_level_;
    TextHighlighter* highlighter_ = nullptr;
    bool log_file_ = false;
    const syntax::Language* language_ = nullptr;
    bool colours_ = true;
    void update_highlighter();
    QToolButton* edit_button_ = nullptr;
    QToolButton* text_save_ = nullptr;
    QToolButton* edit_cancel_ = nullptr;
    bool view_cut_ = false;           // lines too long to lay out show their start only (view_text_ is what shows)
    QString view_text_;
    bool editable_ = false;
    QString edit_why_not_;
    bool editing_ = false;
    bool saving_text_ = false;
    QToolButton* find_button_ = nullptr;  // text only: opens the find bar
    QWidget* find_bar_ = nullptr;
    QLineEdit* find_field_ = nullptr;
    QLabel* find_count_ = nullptr;
    bool find_wanted_ = false;  // the find bar is on: it shows again with the next text, until closed
    std::vector<std::pair<int, int>> matches_;  // positions and lengths in the text
    int current_match_ = -1;
    void mark_matches();
    /// Shows or hides the bar for what the pane shows now, without touching find_wanted_ or the focus.
    void show_find_bar(bool show);
    void select_match(int index);
    /// The find bar's "3 of 12" for the current match.
    void select_match_count();
    /// The matches of `term` in the shown text, added to matches_.
    void collect_matches(const QString& term);
    /// The matches again after the text grew, keeping the current one and what shows.
    void refresh_matches();
    QToolButton* info_ = nullptr;
    QLabel* summary_ = nullptr;
    QPointer<QWidget> info_popup_;
    std::vector<std::pair<QString, QString>> info_rows_;
    QImage original_;  // the picture as loaded; image_ is it turned
    int rotation_ = 0;
    bool save_possible_ = false;
    QString save_why_not_;
    bool saving_ = false;

    Content content_ = Content::Message;
    QImage image_;
    double zoom_ = 1;
    double text_zoom_ = 1;  // the text's zoom, kept for the next text file
    bool fitting_ = true;
    bool docked_ = false;
    bool dragging_ = false;
    QPoint drag_from_;
    QPoint drag_h_v_;
    QPoint press_at_;  // where a press on the canvas started: a click without a drag plays or pauses a video
};

}  // namespace fileem::ui
