#pragma once
// The preview's content (port of the node tree PreviewWindow builds): a header with the file name, the dock
// and close buttons, the shown thing (a message, a picture in a scroll area, or text) and the zoom and pan
// buttons. It knows nothing about loading: PreviewWindow shows what it loaded here. The same widget lives in
// the preview window and, docked, in the main window's splitter.

#include <QImage>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPoint>
#include <QScrollArea>
#include <QScrollBar>
#include <QStackedWidget>
#include <QToolButton>
#include <QWidget>
#include <vector>

#include "ui/mdi.h"

namespace fileem::ui {

class ImageCanvas;

class PreviewPane : public QWidget {
    Q_OBJECT

public:
    enum class Content { Message, Image, Text };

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

    // ---- zoom and pan ----
    /// Image: the scale of its pixels (1 = 100%). Text: the scale of the font.
    double zoom() const { return zoom_; }
    bool fitting() const { return fitting_; }
    void zoom_by(double factor);
    void set_zoom(double zoom);
    /// Images: the whole picture in the pane, never enlarged. Text: back to the normal size.
    void fit_to_window();
    /// Moves the view a quarter of the pane in the direction (-1, 0 or 1 on each axis).
    void pan(int dx, int dy);

    // ---- what it shows (also for tests) ----
    Content content() const { return content_; }
    const QImage& image() const { return image_; }
    QString text() const;
    /// The message while one shows, else empty.
    QString message() const;
    double text_point_size() const;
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

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void apply_zoom();
    void set_tools_enabled(bool on);
    QToolButton* make_button(mdi::Name icon, const QString& tip, const QString& id);

    QLabel* title_ = nullptr;
    QToolButton* dock_ = nullptr;
    QToolButton* close_ = nullptr;
    QStackedWidget* stack_ = nullptr;
    QLabel* message_ = nullptr;
    QScrollArea* scroll_ = nullptr;
    ImageCanvas* canvas_ = nullptr;
    QPlainTextEdit* text_ = nullptr;
    std::vector<QToolButton*> tools_;

    Content content_ = Content::Message;
    QImage image_;
    double zoom_ = 1;
    bool fitting_ = true;
    bool docked_ = false;
    bool dragging_ = false;
    QPoint drag_from_;
    QPoint drag_h_v_;
};

}  // namespace fileem::ui
