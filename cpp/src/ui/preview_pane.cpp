#include "ui/preview_pane.h"

#include <QFontDatabase>
#include <QFormLayout>
#include <QScreen>
#include <QTransform>
#include <QFrame>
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
    column->addWidget(stack_, 1);
    column->addWidget(line());

    // the picture's tools, left-aligned on two rows so a narrow docked pane never pushes a button out of sight:
    // zoom and turning on the first, panning and the image information (button + summary) on the second
    auto* tools = new QWidget(this);
    tools->setObjectName(QStringLiteral("preview-tools"));
    auto* rows = new QVBoxLayout(tools);
    rows->setContentsMargins(6, 4, 6, 4);
    rows->setSpacing(2);
    auto* zoom_row = new QHBoxLayout;
    auto* pan_row = new QHBoxLayout;
    zoom_row->setSpacing(2);
    pan_row->setSpacing(2);
    enum class Group { Zoom, Pan, Turn };
    const struct {
        mdi::Name icon;
        const char* tip;
        const char* id;
        Group group;
    } tool_defs[] = {
        {"mdi2m-magnify-minus-outline", "Zoom out", "preview-zoom-out", Group::Zoom},
        {"mdi2m-magnify-plus-outline", "Zoom in", "preview-zoom-in", Group::Zoom},
        {"mdi2f-fit-to-page-outline", "Fit to window", "preview-fit", Group::Zoom},
        {"mdi2n-numeric-1-box-outline", "Actual size (100%)", "preview-actual", Group::Zoom},
        {"mdi2r-rotate-left", "Rotate left", "preview-rotate-left", Group::Turn},
        {"mdi2r-rotate-right", "Rotate right", "preview-rotate-right", Group::Turn},
        {"mdi2a-arrow-left", "Pan left", "preview-pan-left", Group::Pan},
        {"mdi2a-arrow-right", "Pan right", "preview-pan-right", Group::Pan},
        {"mdi2a-arrow-up", "Pan up", "preview-pan-up", Group::Pan},
        {"mdi2a-arrow-down", "Pan down", "preview-pan-down", Group::Pan},
    };
    for (const auto& d : tool_defs) {
        QToolButton* b = make_button(d.icon, QString::fromLatin1(d.tip), QString::fromLatin1(d.id));
        (d.group == Group::Pan ? pan_row : zoom_row)->addWidget(b);
        (d.group == Group::Turn ? image_tools_ : tools_).push_back(b);
    }
    save_ = make_button("mdi2c-content-save", QStringLiteral("Save the turned picture"), QStringLiteral("preview-save"));
    zoom_row->addWidget(save_);
    zoom_row->addStretch();
    info_ = make_button("mdi2i-information-outline", QStringLiteral("Image information"), QStringLiteral("preview-info"));
    summary_ = new QLabel(tools);
    summary_->setObjectName(QStringLiteral("preview-summary"));
    summary_->setTextFormat(Qt::PlainText);
    summary_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);  // a long summary never widens the pane
    summary_->setForegroundRole(QPalette::PlaceholderText);
    pan_row->addSpacing(8);
    pan_row->addWidget(info_);
    pan_row->addWidget(summary_, 1);
    rows->addLayout(zoom_row);
    rows->addLayout(pan_row);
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
    connect(info_, &QToolButton::clicked, this, &PreviewPane::show_info_popup);
    connect(button(QStringLiteral("preview-pan-left")), &QToolButton::clicked, this, [this] { pan(-1, 0); });
    connect(button(QStringLiteral("preview-pan-right")), &QToolButton::clicked, this, [this] { pan(1, 0); });
    connect(button(QStringLiteral("preview-pan-up")), &QToolButton::clicked, this, [this] { pan(0, -1); });
    connect(button(QStringLiteral("preview-pan-down")), &QToolButton::clicked, this, [this] { pan(0, 1); });
    connect(dock_, &QToolButton::clicked, this, &PreviewPane::dock_clicked);
    connect(close_, &QToolButton::clicked, this, &PreviewPane::close_clicked);

    // Ctrl + wheel zooms like the file views; a drag on the picture pans; a resized pane refits
    scroll_->viewport()->installEventFilter(this);
    canvas_->installEventFilter(this);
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
    content_ = Content::Text;
    image_ = QImage();
    canvas_->set_image(QImage());
    text_->setPlainText(text);
    stack_->setCurrentWidget(text_);
    original_ = QImage();
    rotation_ = 0;
    set_info({}, {});
    set_tools_enabled(true);
    fitting_ = false;
    set_zoom(1);
    text_->horizontalScrollBar()->setValue(0);
    text_->verticalScrollBar()->setValue(0);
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
    return content_ == Content::Text ? text_->horizontalScrollBar() : scroll_->horizontalScrollBar();
}

QScrollBar* PreviewPane::v_bar() const {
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
    if (content_ == Content::Image && !image_.isNull()) {
        if (fitting_) {
            const QSize vp = scroll_->viewport()->size();
            zoom_ = pv::fit_zoom(image_.width(), image_.height(), vp.width(), vp.height());
        }
        canvas_->set_zoom(zoom_, fitting_);
    } else if (content_ == Content::Text) {
        QFont f = text_->font();
        f.setPointSizeF(pv::TEXT_POINTS * zoom_);
        text_->setFont(f);
    }
}

void PreviewPane::pan(int dx, int dy) {
    if (content_ == Content::Message) {
        return;
    }
    QScrollBar* h = h_bar();
    QScrollBar* v = v_bar();
    if (dx != 0 && h->maximum() > 0) {
        h->setValue(h->value() + pv::pan_step(dx, h->pageStep()));
    }
    if (dy != 0 && v->maximum() > 0) {
        v->setValue(v->value() + pv::pan_step(dy, v->pageStep()));
    }
}

bool PreviewPane::eventFilter(QObject* watched, QEvent* event) {
    if (watched == scroll_->viewport()) {
        if (event->type() == QEvent::Resize && fitting_ && content_ == Content::Image) {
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
            return true;
        }
    }
    return QWidget::eventFilter(watched, event);
}

}  // namespace fileem::ui
