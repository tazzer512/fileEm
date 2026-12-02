#pragma once
// The preview's content (port of the node tree PreviewWindow builds): a header with the file name, the dock
// and close buttons, the shown thing (a message, a picture in a scroll area, or text, or a video's
// frames with its player bar) and the tools row
// (zoom, turning, saving, the image information; dragging the picture pans it). It knows nothing about loading: PreviewWindow shows what it loaded here. The same widget lives in
// the preview window and, docked, in the main window's splitter.

#include <QByteArray>
#include <QImage>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPoint>
#include <QPointer>
#include <QScrollArea>
#include <QScrollBar>
#include <QStackedWidget>
#include <QToolButton>
#include <QUrl>
#include <QWidget>
#include <utility>
#include <vector>

#include "ui/mdi.h"

namespace fileem::ui {

class ImageCanvas;
class VideoView;
}  // namespace fileem::ui

class QBuffer;
class QPdfDocument;
class QPdfView;

namespace fileem::ui {

class PreviewPane : public QWidget {
    Q_OBJECT

public:
    enum class Content { Message, Image, Video, Pdf, Text };

    explicit PreviewPane(QWidget* parent = nullptr);

    void set_title(const QString& title);
    /// Docked: the close button shows and the dock button offers to float.
    void set_docked(bool docked);
    bool docked() const { return docked_; }

    void show_message(const QString& message);
    /// Shows a picture fitted to the pane (never enlarged).
    void show_image(const QImage& image);
    /// Shows text at the normal size.
    void show_text(const QString& text);
    /// Plays a video file on the picture canvas (its first frame shows, paused), with the player's bar under it.
    void show_video(const QUrl& file);
    /// A PDF's bytes (read off the UI thread): its pages one below the other, fitted to the width.
    void show_pdf(const QByteArray& bytes);
    /// The player (also for tests).
    VideoView* video() const { return video_; }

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
    /// The scroll bars of what shows (the picture's or the text's).
    QScrollBar* h_bar() const;
    QScrollBar* v_bar() const;
    /// The widget that receives the mouse and the wheel over the picture.
    QWidget* image_viewport() const;
    QSize canvas_size() const;

signals:
    void dock_clicked();
    void close_clicked();
    /// Save, with the quarter turns clockwise (1-3) to keep.
    void save_clicked(int quarters);
    /// The shown video's facts changed (video()->facts()).
    void video_facts_changed();
    /// The shown video can't be played.
    void video_failed(const QString& error);
    /// Save the paused video's frame as a picture.
    void save_frame_clicked();

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
    void hideEvent(QHideEvent* event) override;

private:
    /// A picture or a video's frame shows on the canvas.
    bool shows_picture() const { return content_ == Content::Image || content_ == Content::Video; }
    void stop_video();
    void release_pdf();
    /// The zoom at which the PDF's first page fills the view's width.
    double pdf_fit_zoom() const;
    void apply_zoom();
    void set_tools_enabled(bool on);
    void update_image_tools();
    QToolButton* make_button(mdi::Name icon, const QString& tip, const QString& id);

    QLabel* title_ = nullptr;
    QToolButton* dock_ = nullptr;
    QToolButton* close_ = nullptr;
    QStackedWidget* stack_ = nullptr;
    QLabel* message_ = nullptr;
    QScrollArea* scroll_ = nullptr;
    ImageCanvas* canvas_ = nullptr;
    QPlainTextEdit* text_ = nullptr;
    VideoView* video_ = nullptr;
    QPdfDocument* pdf_ = nullptr;
    QPdfView* pdf_view_ = nullptr;
    QBuffer* pdf_data_ = nullptr;  // what pdf_ reads; replaced per file
    std::vector<QToolButton*> tools_;
    std::vector<QToolButton*> image_tools_;  // turning: pictures only
    QToolButton* save_ = nullptr;
    QToolButton* wrap_ = nullptr;  // text only: word wrap on or off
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
    bool fitting_ = true;
    bool docked_ = false;
    bool dragging_ = false;
    QPoint drag_from_;
    QPoint drag_h_v_;
    QPoint press_at_;  // where a press on the canvas started: a click without a drag plays or pauses a video
};

}  // namespace fileem::ui
