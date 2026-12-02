#include "ui/preview_pane.h"

#include <QApplication>
#include <QTextCursor>
#include <QSignalBlocker>
#include <QKeyEvent>
#include <QBuffer>
#include <QLocale>
#include <QDateTime>
#include <QPdfDocument>
#include <QPdfView>
#include <QFontDatabase>
#include <QFormLayout>
#include <QScreen>
#include <QTransform>
#include <QFrame>
#include <QHideEvent>
#include <QHBoxLayout>
#include <QMouseEvent>
#include <QPainter>
#include <QPaintEvent>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>

#include "core/preview_zoom.h"
#include "ui/qt_text.h"
#include "ui/mdi.h"
#include "ui/video_view.h"

namespace fileem::ui {

namespace pv = fileem::preview_view;

/// Draws the picture at the pane's zoom: the widget has the picture's shown size and paints only what is exposed
/// (a picture at zoom 32 would be a pixmap of gigabytes). Shrinking uses a smooth, cached copy.
class ImageCanvas : public QWidget {
public:
    explicit ImageCanvas(QWidget* parent = nullptr) : QWidget(parent) {
        setObjectName(QStringLiteral("preview-canvas"));
        setCursor(Qt::OpenHandCursor);
        setAttribute(Qt::WA_OpaquePaintEvent, false);
    }

    void set_image(const QImage& image) {
        image_ = image;
        reduced_ = QImage();
        update();
    }

    void set_zoom(double zoom, bool fitting) {
        // fitting rounds down: a canvas a pixel bigger than its viewport would raise a scroll bar and shrink the viewport
        const auto side = [&](int n) {
            const double v = n * zoom;
            return std::max(1, static_cast<int>(fitting ? std::floor(v + 1e-6) : std::lround(v)));
        };
        zoom_ = zoom;
        if (!image_.isNull()) {
            setFixedSize(side(image_.width()), side(image_.height()));
        }
        update();
    }

protected:
    void paintEvent(QPaintEvent* event) override {
        if (image_.isNull()) {
            return;
        }
        QPainter p(this);
        const QRect exposed = event->rect();
        if (zoom_ < 1 && width() < image_.width()) {
            if (reduced_.size() != size()) {
                reduced_ = image_.scaled(size(), Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
            }
            p.drawImage(exposed, reduced_, exposed);
            return;
        }
        const double sx = static_cast<double>(width()) / image_.width();
        const double sy = static_cast<double>(height()) / image_.height();
        p.setRenderHint(QPainter::SmoothPixmapTransform, zoom_ < 4);
        const QRectF source(exposed.x() / sx, exposed.y() / sy, exposed.width() / sx, exposed.height() / sy);
        p.drawImage(QRectF(exposed), image_, source);
    }

private:
    QImage image_;
    QImage reduced_;
    double zoom_ = 1;
};

QToolButton* PreviewPane::make_button(mdi::Name icon, const QString& tip, const QString& id) {
    auto* b = new QToolButton(this);
    b->setText(tip);
    b->setIcon(mdi::icon(icon));  // Java's preview tools are icon buttons
    b->setProperty("icon-id", mdi::id(icon));
    b->setToolTip(tip);
    b->setAccessibleName(tip);
    b->setObjectName(id);
    b->setAutoRaise(true);
    b->setFocusPolicy(Qt::NoFocus);  // the keys keep driving the file list
    return b;
}

PreviewPane::PreviewPane(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("preview-window"));
    setMinimumWidth(200);
    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(0, 0, 0, 0);
    column->setSpacing(0);

    // header
    auto* header = new QWidget(this);
    header->setObjectName(QStringLiteral("preview-header"));
    auto* head = new QHBoxLayout(header);
    head->setContentsMargins(8, 4, 6, 4);
    head->setSpacing(2);
    title_ = new QLabel(header);
    title_->setObjectName(QStringLiteral("preview-title"));
    title_->setTextFormat(Qt::PlainText);
    title_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);  // a long name never widens the pane
    QFont bold = title_->font();
    bold.setBold(true);
    title_->setFont(bold);
    dock_ = make_button("mdi2d-dock-right", QStringLiteral("Dock in the main window"), QStringLiteral("preview-dock"));
    close_ = make_button("mdi2c-close", QStringLiteral("Close the preview (F3)"), QStringLiteral("preview-close"));
    close_->setVisible(false);
    head->addWidget(title_, 1);
    head->addWidget(dock_);
    head->addWidget(close_);
    column->addWidget(header);

    auto line = [this] {
        auto* f = new QFrame(this);
        f->setFrameShape(QFrame::HLine);
        f->setFrameShadow(QFrame::Plain);
        f->setForegroundRole(QPalette::Mid);
        return f;
    };
    column->addWidget(line());

    // the shown thing
    stack_ = new QStackedWidget(this);
    message_ = new QLabel(stack_);
    message_->setObjectName(QStringLiteral("preview-message"));
    message_->setTextFormat(Qt::PlainText);
    message_->setWordWrap(true);
    message_->setAlignment(Qt::AlignCenter);
    message_->setMargin(16);
    message_->setForegroundRole(QPalette::PlaceholderText);
    scroll_ = new QScrollArea(stack_);
    scroll_->setObjectName(QStringLiteral("preview-scroll"));
    scroll_->setFrameShape(QFrame::NoFrame);
    scroll_->setAlignment(Qt::AlignCenter);  // a picture smaller than the pane sits in the middle
    scroll_->setWidgetResizable(false);
    scroll_->setBackgroundRole(QPalette::Base);
    canvas_ = new ImageCanvas;
    scroll_->setWidget(canvas_);
    text_ = new QPlainTextEdit(stack_);
    text_->setObjectName(QStringLiteral("preview-text"));
    text_->setReadOnly(true);
    text_->setFrameShape(QFrame::NoFrame);
    text_->setLineWrapMode(QPlainTextEdit::NoWrap);
    QFont mono = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    mono.setPointSizeF(pv::TEXT_POINTS);
    text_->setFont(mono);
    stack_->addWidget(message_);
    stack_->addWidget(scroll_);
    stack_->addWidget(text_);
    pdf_ = new QPdfDocument(this);
    pdf_view_ = new QPdfView(stack_);
    pdf_view_->setObjectName(QStringLiteral("preview-pdf"));
    pdf_view_->setFrameShape(QFrame::NoFrame);
    pdf_view_->setPageMode(QPdfView::PageMode::MultiPage);
    pdf_view_->setZoomMode(QPdfView::ZoomMode::Custom);
    pdf_view_->setDocument(pdf_);
    stack_->addWidget(pdf_view_);
    connect(pdf_, &QPdfDocument::statusChanged, this, [this](QPdfDocument::Status status) {
        if (content_ != Content::Pdf) {
            return;
        }
        if (status == QPdfDocument::Status::Ready) {
            const int pages = pdf_->pageCount();
            std::vector<std::pair<QString, QString>> rows{{QStringLiteral("Pages"), QString::number(pages)}};
            const std::pair<QPdfDocument::MetaDataField, const char*> fields[] = {
                {QPdfDocument::MetaDataField::Title, "Title"},     {QPdfDocument::MetaDataField::Author, "Author"},
                {QPdfDocument::MetaDataField::Subject, "Subject"}, {QPdfDocument::MetaDataField::Creator, "Creator"},
                {QPdfDocument::MetaDataField::Producer, "Producer"},
            };
            for (const auto& [field, label] : fields) {
                const QString value = pdf_->metaData(field).toString().trimmed();
                if (!value.isEmpty()) {
                    rows.emplace_back(QString::fromLatin1(label), value);
                }
            }
            const QDateTime created = pdf_->metaData(QPdfDocument::MetaDataField::CreationDate).toDateTime();
            if (created.isValid()) {
                rows.emplace_back(QStringLiteral("Created"), QLocale().toString(created, QLocale::ShortFormat));
            }
            set_info(pages == 1 ? QStringLiteral("1 page") : QStringLiteral("%1 pages").arg(pages), std::move(rows));
            apply_zoom();
        } else if (status == QPdfDocument::Status::Error) {
            const bool password = pdf_->error() == QPdfDocument::Error::IncorrectPassword;
            const QString message = password ? QStringLiteral("This PDF is protected by a password.")
                                             : QStringLiteral("Cannot show this PDF.");
            // not inside the document's own signal: the message closes the document
            QMetaObject::invokeMethod(
                this,
                [this, message, buffer = QPointer<QBuffer>(pdf_data_)] {
                    if (content_ == Content::Pdf && buffer && buffer == pdf_data_) {
                        show_message(message);
                    }
                },
                Qt::QueuedConnection);
        }
    });
    column->addWidget(stack_, 1);
    video_ = new VideoView(this);
    video_->hide();
    column->addWidget(video_);
    connect(video_, &VideoView::frame, this, [this](const QImage& frame) {
        if (content_ != Content::Video) {
            return;
        }
        const bool new_size = image_.size() != frame.size();
        image_ = frame;
        canvas_->set_image(frame);
        if (new_size) {
            apply_zoom();
        }
    });
    connect(video_, &VideoView::facts_changed, this, [this] {
        if (content_ == Content::Video) {
            emit video_facts_changed();
        }
    });
    connect(video_, &VideoView::save_frame_clicked, this, [this] {
        if (content_ == Content::Video) {
            emit save_frame_clicked();
        }
    });
    connect(video_, &VideoView::failed, this, [this](const QString& error) {
        if (content_ == Content::Video) {
            emit video_failed(error);
        }
    });
    column->addWidget(line());

    // the picture's tools on one row, left-aligned: zoom, turning and saving, then the image information (button +
    // summary, which shrinks first so a narrow docked pane never pushes a button out of sight). Dragging the picture
    // pans it (no pan buttons).
    auto* tools = new QWidget(this);
    tools->setObjectName(QStringLiteral("preview-tools"));
    auto* row = new QHBoxLayout(tools);
    row->setContentsMargins(6, 4, 6, 4);
    row->setSpacing(2);
    const struct {
        mdi::Name icon;
        const char* tip;
        const char* id;
        bool turn;
    } tool_defs[] = {
        {"mdi2m-magnify-minus-outline", "Zoom out", "preview-zoom-out", false},
        {"mdi2m-magnify-plus-outline", "Zoom in", "preview-zoom-in", false},
        {"mdi2f-fit-to-page-outline", "Fit to window", "preview-fit", false},
        {"mdi2n-numeric-1-box-outline", "Actual size (100%)", "preview-actual", false},
        {"mdi2r-rotate-left", "Rotate left", "preview-rotate-left", true},
        {"mdi2r-rotate-right", "Rotate right", "preview-rotate-right", true},
    };
    for (const auto& d : tool_defs) {
        QToolButton* b = make_button(d.icon, QString::fromLatin1(d.tip), QString::fromLatin1(d.id));
        row->addWidget(b);
        (d.turn ? image_tools_ : tools_).push_back(b);
    }
    wrap_ = make_button("mdi2w-wrap", QStringLiteral("Word wrap"), QStringLiteral("preview-wrap"));
    wrap_->setCheckable(true);  // off by default: lines run on, as in the file
    row->addWidget(wrap_);
    find_button_ = make_button("mdi2m-magnify", QStringLiteral("Find in the text"), QStringLiteral("preview-find"));
    find_button_->setCheckable(true);
    row->addWidget(find_button_);
    save_ = make_button("mdi2c-content-save", QStringLiteral("Save the turned picture"), QStringLiteral("preview-save"));
    row->addWidget(save_);
    info_ = make_button("mdi2i-information-outline", QStringLiteral("Image information"), QStringLiteral("preview-info"));
    summary_ = new QLabel(tools);
    summary_->setObjectName(QStringLiteral("preview-summary"));
    summary_->setTextFormat(Qt::PlainText);
    summary_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);  // a long summary never widens the pane
    summary_->setForegroundRole(QPalette::PlaceholderText);
    row->addSpacing(8);
    row->addWidget(info_);
    row->addWidget(summary_, 1);
    // the find bar (text only), between the text and the tools
    find_bar_ = new QWidget(this);
    find_bar_->setObjectName(QStringLiteral("preview-find-bar"));
    auto* find_row = new QHBoxLayout(find_bar_);
    find_row->setContentsMargins(6, 4, 6, 0);
    find_row->setSpacing(2);
    find_field_ = new QLineEdit(find_bar_);
    find_field_->setObjectName(QStringLiteral("preview-find-field"));
    find_field_->setPlaceholderText(QStringLiteral("Find"));
    find_field_->setClearButtonEnabled(true);
    find_field_->installEventFilter(this);  // Enter, Shift+Enter, Escape
    find_count_ = new QLabel(find_bar_);
    find_count_->setObjectName(QStringLiteral("preview-find-count"));
    find_count_->setForegroundRole(QPalette::PlaceholderText);
    QToolButton* previous = make_button("mdi2a-arrow-up", QStringLiteral("Previous match (Shift+Enter)"),
                                        QStringLiteral("preview-find-previous"));
    QToolButton* next = make_button("mdi2a-arrow-down", QStringLiteral("Next match (Enter)"), QStringLiteral("preview-find-next"));
    QToolButton* close_find = make_button("mdi2c-close", QStringLiteral("Close the find bar (Escape)"),
                                          QStringLiteral("preview-find-close"));
    find_row->addWidget(find_field_, 1);
    find_row->addWidget(find_count_);
    find_row->addWidget(previous);
    find_row->addWidget(next);
    find_row->addWidget(close_find);
    find_bar_->hide();
    column->addWidget(find_bar_);
    connect(find_field_, &QLineEdit::textChanged, this, [this](const QString& term) { find(term); });
    connect(previous, &QToolButton::clicked, this, [this] { find_next(true); });
    connect(next, &QToolButton::clicked, this, [this] { find_next(false); });
    connect(close_find, &QToolButton::clicked, this, [this] { set_find_open(false); });
    connect(find_button_, &QToolButton::toggled, this, [this](bool on) { set_find_open(on); });
    column->addWidget(tools);

    connect(button(QStringLiteral("preview-zoom-in")), &QToolButton::clicked, this, [this] { zoom_by(pv::ZOOM_STEP); });
    connect(button(QStringLiteral("preview-zoom-out")), &QToolButton::clicked, this,
            [this] { zoom_by(1 / pv::ZOOM_STEP); });
    connect(button(QStringLiteral("preview-fit")), &QToolButton::clicked, this, [this] { fit_to_window(); });
    connect(button(QStringLiteral("preview-actual")), &QToolButton::clicked, this, [this] { set_zoom(1); });
    connect(button(QStringLiteral("preview-rotate-left")), &QToolButton::clicked, this, [this] { rotate(-1); });
    connect(button(QStringLiteral("preview-rotate-right")), &QToolButton::clicked, this, [this] { rotate(1); });
    connect(save_, &QToolButton::clicked, this, [this] {
        if (rotation_ != 0 && save_possible_ && !saving_) {
            emit save_clicked(rotation_);
        }
    });
    connect(wrap_, &QToolButton::toggled, this, [this](bool on) {
        text_->setLineWrapMode(on ? QPlainTextEdit::WidgetWidth : QPlainTextEdit::NoWrap);
    });
    connect(info_, &QToolButton::clicked, this, &PreviewPane::show_info_popup);
    connect(dock_, &QToolButton::clicked, this, &PreviewPane::dock_clicked);
    connect(close_, &QToolButton::clicked, this, &PreviewPane::close_clicked);

    // Ctrl + wheel zooms like the file views; a drag on the picture pans; a resized pane refits
    scroll_->viewport()->installEventFilter(this);
    canvas_->installEventFilter(this);
    pdf_view_->viewport()->installEventFilter(this);
    text_->viewport()->installEventFilter(this);  // a read-only QPlainTextEdit zooms its own font on Ctrl+wheel otherwise
    set_docked(false);
    show_message(QStringLiteral("Select a file to preview it."));
}

void PreviewPane::set_title(const QString& title) {
    title_->setText(title);
    title_->setToolTip(plain_tooltip(title));  // a file name, never markup
}

void PreviewPane::set_docked(bool docked) {
    docked_ = docked;
    const mdi::Name icon = docked ? mdi::Name("mdi2d-dock-window") : mdi::Name("mdi2d-dock-right");
    dock_->setIcon(mdi::icon(icon));
    dock_->setProperty("icon-id", mdi::id(icon));
    dock_->setToolTip(docked ? QStringLiteral("Float in its own window") : QStringLiteral("Dock in the main window"));
    dock_->setText(dock_->toolTip());
    dock_->setAccessibleName(dock_->toolTip());
    close_->setVisible(docked);
}

QToolButton* PreviewPane::button(const QString& id) const {
    return findChild<QToolButton*>(id);
}

void PreviewPane::set_tools_enabled(bool on) {
    for (QToolButton* b : tools_) {
        b->setEnabled(on);
    }
    update_image_tools();
}

void PreviewPane::update_image_tools() {
    const bool picture = content_ == Content::Image;
    wrap_->setVisible(content_ == Content::Text);
    find_button_->setVisible(content_ == Content::Text);
    show_find_bar(find_wanted_ && content_ == Content::Text);
    for (QToolButton* b : image_tools_) {
        b->setEnabled(picture && !saving_);
    }
    save_->setEnabled(picture && rotation_ != 0 && save_possible_ && !saving_);
    save_->setToolTip(picture && !save_possible_ && !save_why_not_.isEmpty() ? save_why_not_
                                                                             : QStringLiteral("Save the turned picture"));
}

void PreviewPane::rotate(int quarters) {
    if (content_ != Content::Image || original_.isNull() || saving_) {
        return;
    }
    rotation_ = ((rotation_ + quarters) % 4 + 4) % 4;
    image_ = rotation_ == 0 ? original_ : original_.transformed(QTransform().rotate(90.0 * rotation_));
    canvas_->set_image(image_);
    if (fitting_) {
        fit_to_window();
    } else {
        apply_zoom();
    }
    update_image_tools();
}

void PreviewPane::set_save_possible(bool possible, const QString& why_not) {
    save_possible_ = possible;
    save_why_not_ = why_not;
    update_image_tools();
}

void PreviewPane::set_saving(bool saving) {
    saving_ = saving;
    update_image_tools();
}

void PreviewPane::accept_rotation() {
    original_ = image_;
    rotation_ = 0;
    update_image_tools();
}

void PreviewPane::set_info(const QString& summary, std::vector<std::pair<QString, QString>> rows) {
    info_rows_ = std::move(rows);
    summary_->setText(summary);
    summary_->setToolTip(plain_tooltip(summary));
    info_->setVisible(!info_rows_.empty());
    summary_->setVisible(!summary.isEmpty());
    if (info_popup_) {
        info_popup_->close();
    }
}

QString PreviewPane::info_summary() const {
    return summary_->text();
}

void PreviewPane::show_info_popup() {
    if (info_rows_.empty()) {
        return;
    }
    if (info_popup_) {
        info_popup_->close();
    }
    auto* popup = new QFrame(this, Qt::Popup);
    popup->setObjectName(QStringLiteral("preview-info-popup"));
    popup->setAttribute(Qt::WA_DeleteOnClose);
    popup->setFrameShape(QFrame::StyledPanel);
    auto* form = new QFormLayout(popup);
    form->setContentsMargins(12, 10, 12, 10);
    form->setHorizontalSpacing(16);
    form->setLabelAlignment(Qt::AlignLeft);
    for (const auto& [label, value] : info_rows_) {
        auto* name = new QLabel(label, popup);
        name->setTextFormat(Qt::PlainText);
        name->setForegroundRole(QPalette::PlaceholderText);
        auto* text = new QLabel(value, popup);
        text->setTextFormat(Qt::PlainText);  // EXIF text and file names, never markup
        text->setTextInteractionFlags(Qt::TextSelectableByMouse);
        text->setWordWrap(true);
        text->setMaximumWidth(420);
        form->addRow(name, text);
    }
    popup->adjustSize();
    // above the button, inside the screen
    const QPoint at = info_->mapToGlobal(QPoint(0, 0));
    QPoint pos(at.x(), at.y() - popup->height() - 4);
    if (const QScreen* screen = info_->screen()) {
        const QRect area = screen->availableGeometry();
        pos.setX(std::clamp(pos.x(), area.left(), std::max(area.left(), area.right() - popup->width())));
        if (pos.y() < area.top()) {
            pos.setY(at.y() + info_->height() + 4);
        }
    }
    popup->move(pos);
    info_popup_ = popup;
    popup->show();
}

void PreviewPane::show_message(const QString& message) {
    stop_video();
    release_pdf();
    content_ = Content::Message;
    image_ = QImage();
    canvas_->set_image(QImage());
    text_->clear();
    message_->setText(message);
    stack_->setCurrentWidget(message_);
    original_ = QImage();
    rotation_ = 0;
    set_info({}, {});
    set_tools_enabled(false);
}

void PreviewPane::show_image(const QImage& image) {
    stop_video();
    release_pdf();
    content_ = Content::Image;
    image_ = image;
    original_ = image;
    rotation_ = 0;
    text_->clear();
    canvas_->set_image(image);
    stack_->setCurrentWidget(scroll_);
    set_tools_enabled(true);
    fit_to_window();
}

void PreviewPane::show_text(const QString& text) {
    stop_video();
    release_pdf();
    content_ = Content::Text;
    image_ = QImage();
    canvas_->set_image(QImage());
    text_->setPlainText(text);
    stack_->setCurrentWidget(text_);
    original_ = QImage();
    rotation_ = 0;
    set_info({}, {});
    set_tools_enabled(true);
    show_find_bar(find_wanted_);  // the same term in the new text; the focus stays where it is
    fitting_ = false;
    set_zoom(1);
    text_->horizontalScrollBar()->setValue(0);
    text_->verticalScrollBar()->setValue(0);
}

void PreviewPane::show_video(const QUrl& file) {
    stop_video();
    release_pdf();
    content_ = Content::Video;
    image_ = QImage();
    original_ = QImage();
    rotation_ = 0;
    text_->clear();
    canvas_->set_image(QImage());
    stack_->setCurrentWidget(scroll_);
    set_info({}, {});
    set_tools_enabled(true);
    fitting_ = true;
    video_->show();
    video_->open(file);
}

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
        text_->setExtraSelections({});
    }
}

void PreviewPane::find(const QString& term) {
    matches_.clear();
    current_match_ = -1;
    if (content_ == Content::Text && !term.isEmpty()) {
        constexpr std::size_t MAX_MATCHES = 10000;
        const QString all = text_->toPlainText();
        for (qsizetype at = all.indexOf(term, 0, Qt::CaseInsensitive); at >= 0 && matches_.size() < MAX_MATCHES;
             at = all.indexOf(term, at + term.size(), Qt::CaseInsensitive)) {
            matches_.emplace_back(static_cast<int>(at), static_cast<int>(term.size()));
        }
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
    const bool term = !find_field_->text().isEmpty();
    find_count_->setText(!term ? QString()
                         : matches_.empty() ? QStringLiteral("No matches")
                                            : QStringLiteral("%1 of %2").arg(current_match_ + 1).arg(matches_.size()));
}

QString PreviewPane::selected_text() const {
    return text_->textCursor().selectedText();
}

void PreviewPane::release_pdf() {
    if (pdf_data_ == nullptr) {
        return;
    }
    pdf_->close();
    delete pdf_data_;
    pdf_data_ = nullptr;
}

int PreviewPane::pdf_pages() const {
    return content_ == Content::Pdf && pdf_->status() == QPdfDocument::Status::Ready ? pdf_->pageCount() : 0;
}

double PreviewPane::pdf_fit_zoom() const {
    if (pdf_->status() != QPdfDocument::Status::Ready || pdf_->pageCount() == 0) {
        return 1;
    }
    const double page_px = pdf_->pagePointSize(0).width() * pdf_view_->logicalDpiX() / 72.0;
    const QMargins m = pdf_view_->documentMargins();
    const int room = pdf_view_->viewport()->width() - m.left() - m.right();
    return page_px > 0 && room > 0 ? pv::clamp_zoom(room / page_px) : 1;
}

void PreviewPane::show_pdf(const QByteArray& bytes) {
    stop_video();
    release_pdf();
    content_ = Content::Pdf;
    image_ = QImage();
    canvas_->set_image(QImage());
    text_->clear();
    original_ = QImage();
    rotation_ = 0;
    set_info({}, {});
    stack_->setCurrentWidget(pdf_view_);
    set_tools_enabled(true);
    fitting_ = true;
    pdf_data_ = new QBuffer(this);
    pdf_data_->setData(bytes);
    pdf_data_->open(QIODevice::ReadOnly);
    pdf_->load(pdf_data_);  // statusChanged: Ready fills in the facts and fits, Error shows a message
}

void PreviewPane::stop_video() {
    if (video_->is_open()) {
        video_->close();
    }
    video_->hide();
}

void PreviewPane::hideEvent(QHideEvent* event) {
    video_->pause();  // a hidden preview (switched off, the window closed) plays nothing
    QWidget::hideEvent(event);
}

QString PreviewPane::text() const {
    return content_ == Content::Text ? text_->toPlainText() : QString();
}

QString PreviewPane::message() const {
    return content_ == Content::Message ? message_->text() : QString();
}

double PreviewPane::text_point_size() const {
    return text_->font().pointSizeF();
}

QScrollBar* PreviewPane::h_bar() const {
    if (content_ == Content::Pdf) {
        return pdf_view_->horizontalScrollBar();
    }
    return content_ == Content::Text ? text_->horizontalScrollBar() : scroll_->horizontalScrollBar();
}

QScrollBar* PreviewPane::v_bar() const {
    if (content_ == Content::Pdf) {
        return pdf_view_->verticalScrollBar();
    }
    return content_ == Content::Text ? text_->verticalScrollBar() : scroll_->verticalScrollBar();
}

QWidget* PreviewPane::image_viewport() const {
    return scroll_->viewport();
}

QSize PreviewPane::canvas_size() const {
    return canvas_->size();
}

void PreviewPane::zoom_by(double factor) {
    set_zoom(zoom_ * factor);
}

void PreviewPane::set_zoom(double zoom) {
    fitting_ = false;
    zoom_ = pv::clamp_zoom(zoom);
    apply_zoom();
}

void PreviewPane::fit_to_window() {
    if (content_ == Content::Text) {
        set_zoom(1);
        return;
    }
    fitting_ = true;
    apply_zoom();
}

void PreviewPane::apply_zoom() {
    if (shows_picture() && !image_.isNull()) {
        if (fitting_) {
            const QSize vp = scroll_->viewport()->size();
            zoom_ = pv::fit_zoom(image_.width(), image_.height(), vp.width(), vp.height());
        }
        canvas_->set_zoom(zoom_, fitting_);
    } else if (content_ == Content::Pdf) {
        if (fitting_) {
            zoom_ = pdf_fit_zoom();
        }
        pdf_view_->setZoomFactor(zoom_);
    } else if (content_ == Content::Text) {
        QFont f = text_->font();
        f.setPointSizeF(pv::TEXT_POINTS * zoom_);
        text_->setFont(f);
    }
}

bool PreviewPane::eventFilter(QObject* watched, QEvent* event) {
    if (watched == scroll_->viewport()) {
        if (event->type() == QEvent::Resize && fitting_ && shows_picture()) {
            apply_zoom();
        } else if (event->type() == QEvent::Wheel) {
            auto* w = static_cast<QWheelEvent*>(event);
            if ((w->modifiers() & Qt::ControlModifier) && w->angleDelta().y() != 0) {
                zoom_by(w->angleDelta().y() > 0 ? pv::ZOOM_STEP : 1 / pv::ZOOM_STEP);
                return true;
            }
        }
    } else if (watched == find_field_ && event->type() == QEvent::KeyPress) {
        auto* k = static_cast<QKeyEvent*>(event);
        if (k->key() == Qt::Key_Return || k->key() == Qt::Key_Enter) {
            find_next(k->modifiers() & Qt::ShiftModifier);
            return true;
        }
        if (k->key() == Qt::Key_Escape && k->modifiers() == Qt::NoModifier) {
            set_find_open(false);
            return true;
        }
    } else if (watched == pdf_view_->viewport()) {
        if (event->type() == QEvent::Resize && fitting_ && content_ == Content::Pdf) {
            apply_zoom();
        } else if (event->type() == QEvent::Wheel) {
            auto* w = static_cast<QWheelEvent*>(event);
            if ((w->modifiers() & Qt::ControlModifier) && w->angleDelta().y() != 0) {
                zoom_by(w->angleDelta().y() > 0 ? pv::ZOOM_STEP : 1 / pv::ZOOM_STEP);
                return true;
            }
        }
    } else if (watched == text_->viewport()) {
        // only Ctrl+wheel: the mouse stays the text edit's (selecting and copying text)
        if (event->type() == QEvent::Wheel) {
            auto* w = static_cast<QWheelEvent*>(event);
            if ((w->modifiers() & Qt::ControlModifier) && w->angleDelta().y() != 0) {
                zoom_by(w->angleDelta().y() > 0 ? pv::ZOOM_STEP : 1 / pv::ZOOM_STEP);
                return true;
            }
        }
    } else if (watched == canvas_) {
        const auto type = event->type();
        if (type == QEvent::Wheel) {
            auto* w = static_cast<QWheelEvent*>(event);
            if ((w->modifiers() & Qt::ControlModifier) && w->angleDelta().y() != 0) {
                zoom_by(w->angleDelta().y() > 0 ? pv::ZOOM_STEP : 1 / pv::ZOOM_STEP);
                return true;
            }
        } else if (type == QEvent::MouseButtonPress && static_cast<QMouseEvent*>(event)->button() == Qt::LeftButton) {
            dragging_ = true;
            drag_from_ = static_cast<QMouseEvent*>(event)->globalPosition().toPoint();
            press_at_ = drag_from_;
            drag_h_v_ = QPoint(scroll_->horizontalScrollBar()->value(), scroll_->verticalScrollBar()->value());
            canvas_->setCursor(Qt::ClosedHandCursor);
            return true;
        } else if (type == QEvent::MouseMove && dragging_) {
            const QPoint delta = static_cast<QMouseEvent*>(event)->globalPosition().toPoint() - drag_from_;
            scroll_->horizontalScrollBar()->setValue(drag_h_v_.x() - delta.x());
            scroll_->verticalScrollBar()->setValue(drag_h_v_.y() - delta.y());
            return true;
        } else if (type == QEvent::MouseButtonRelease && dragging_) {
            dragging_ = false;
            canvas_->setCursor(Qt::OpenHandCursor);
            const QPoint moved = static_cast<QMouseEvent*>(event)->globalPosition().toPoint() - press_at_;
            if (content_ == Content::Video && moved.manhattanLength() < QApplication::startDragDistance()) {
                video_->toggle_play();  // a click, not a drag
            }
            return true;
        }
    }
    return QWidget::eventFilter(watched, event);
}

}  // namespace fileem::ui
