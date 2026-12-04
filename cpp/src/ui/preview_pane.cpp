#include "ui/preview_pane.h"

#include <QApplication>
#include <QMenu>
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
#include <QSyntaxHighlighter>
#include <QTextBlock>
#include <QTextLayout>
#include <algorithm>
#include <cmath>

#include "core/file_types.h"
#include "core/preview_lines.h"
#include "core/syntax.h"
#include "core/preview_zoom.h"
#include "ui/dialogs.h"
#include "ui/qt_text.h"
#include "ui/mdi.h"
#include "ui/model_view.h"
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

/// Colours the text: a log file's lines by their level (core/preview_lines log_level), or a language's syntax
/// (core/syntax, its line state kept in the block state), in the theme's colours.
class TextHighlighter : public QSyntaxHighlighter {
public:
    explicit TextHighlighter(QTextDocument* doc) : QSyntaxHighlighter(doc) {}

    /// What to colour: `log` lines by level, else `language`'s syntax; nothing while off.
    void configure(bool on, bool log, const syntax::Language* language) {
        on = on && (log || language != nullptr);
        if (on == on_ && log == log_ && language == language_) {
            return;
        }
        on_ = on;
        log_ = log;
        language_ = language;
        rehighlight();
    }

    static QColor colour(preview::LogLevel level) {
        switch (level) {
            case preview::LogLevel::Error:
                return mdi::color("log-error");
            case preview::LogLevel::Warning:
                return mdi::color("log-warning");
            case preview::LogLevel::Debug:
                return mdi::color("log-debug");
            case preview::LogLevel::None:
                break;
        }
        return {};
    }

    static QTextCharFormat format(syntax::Kind kind) {
        static constexpr std::array<const char*, 10> TOKENS{
            "syntax-comment", "syntax-string", "syntax-number",    "syntax-keyword", "syntax-literal",
            "syntax-key",     "syntax-tag",    "syntax-attribute", "syntax-section", "syntax-meta"};
        QTextCharFormat f;
        f.setForeground(mdi::color(TOKENS.at(static_cast<std::size_t>(kind))));
        if (kind == syntax::Kind::Comment) {
            f.setFontItalic(true);
        }
        return f;
    }

protected:
    void highlightBlock(const QString& line) override {
        if (!on_) {
            setCurrentBlockState(-1);
            return;
        }
        if (log_) {
            const QColor c = colour(preview::log_level(line.toStdString()));
            if (c.isValid()) {
                setFormat(0, static_cast<int>(line.size()), c);
            }
            return;
        }
        const int before = std::max(0, previousBlockState());
        spans_.clear();
        const std::u16string_view text(reinterpret_cast<const char16_t*>(line.utf16()),
                                        static_cast<std::size_t>(line.size()));
        setCurrentBlockState(syntax::highlight(*language_, text, before, spans_));
        for (const syntax::Span& s : spans_) {
            setFormat(static_cast<int>(s.start), static_cast<int>(s.length), format(s.kind));
        }
    }

private:
    bool on_ = false;
    bool log_ = false;
    const syntax::Language* language_ = nullptr;
    std::vector<syntax::Span> spans_;
};

/// Rendered Markdown: read-only, links are not followed (a click would navigate away from the file) and nothing is
/// loaded from the file's references (an image could be anything, of any size).
class MarkdownView : public QTextBrowser {
public:
    explicit MarkdownView(QWidget* parent = nullptr) : QTextBrowser(parent) {
        setObjectName(QStringLiteral("preview-markdown-view"));
        setOpenLinks(false);
        setOpenExternalLinks(false);
        setFrameShape(QFrame::NoFrame);
        setFocusPolicy(Qt::ClickFocus);
        document()->setDocumentMargin(12);
    }

    QVariant loadResource(int, const QUrl&) override { return {}; }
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
    markdown_view_ = new MarkdownView(stack_);
    stack_->addWidget(message_);
    stack_->addWidget(scroll_);
    stack_->addWidget(text_);
    stack_->addWidget(markdown_view_);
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
    markdown_button_ = make_button("mdi2l-language-markdown-outline", QStringLiteral("Show as text"),
                                   QStringLiteral("preview-markdown"));
    markdown_button_->setCheckable(true);  // checked: rendered
    row->addWidget(markdown_button_);
    whole_text_ = make_button("mdi2f-file-document-outline", QStringLiteral("Show the whole file"),
                              QStringLiteral("preview-whole-text"));
    whole_text_->setText(QStringLiteral("Show all"));
    whole_text_->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);  // the one tool that says what it does
    row->addWidget(whole_text_);
    edit_button_ = make_button("mdi2p-pencil-outline", QStringLiteral("Edit"), QStringLiteral("preview-edit"));
    row->addWidget(edit_button_);
    text_save_ = make_button("mdi2c-content-save", QStringLiteral("Save (Ctrl+S)"), QStringLiteral("preview-text-save"));
    row->addWidget(text_save_);
    edit_cancel_ = make_button("mdi2c-close", QStringLiteral("Cancel editing"), QStringLiteral("preview-edit-cancel"));
    row->addWidget(edit_cancel_);
    line_filter_button_ = make_button("mdi2f-filter-outline", QStringLiteral("Show only lines with\u2026"),
                                      QStringLiteral("preview-line-filter"));
    line_filter_button_->setCheckable(true);
    row->addWidget(line_filter_button_);
    colours_button_ = make_button("mdi2p-palette-outline", QStringLiteral("Colours"), QStringLiteral("preview-colours"));
    colours_button_->setCheckable(true);
    row->addWidget(colours_button_);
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
    // the line filter's bar (text only), above the find bar
    line_filter_bar_ = new QWidget(this);
    line_filter_bar_->setObjectName(QStringLiteral("preview-line-filter-bar"));
    auto* filter_row = new QHBoxLayout(line_filter_bar_);
    filter_row->setContentsMargins(6, 4, 6, 0);
    filter_row->setSpacing(2);
    line_filter_field_ = new QLineEdit(line_filter_bar_);
    line_filter_field_->setObjectName(QStringLiteral("preview-line-filter-field"));
    line_filter_field_->setPlaceholderText(QStringLiteral("Show only lines with\u2026 (*, ?)"));
    line_filter_field_->setClearButtonEnabled(true);
    line_filter_field_->installEventFilter(this);  // Escape
    line_filter_count_ = new QLabel(line_filter_bar_);
    line_filter_count_->setObjectName(QStringLiteral("preview-line-filter-count"));
    line_filter_count_->setForegroundRole(QPalette::PlaceholderText);
    QToolButton* close_filter = make_button("mdi2c-close", QStringLiteral("Show every line (Escape)"),
                                            QStringLiteral("preview-line-filter-close"));
    filter_row->addWidget(line_filter_field_, 1);
    filter_row->addWidget(line_filter_count_);
    filter_row->addWidget(close_filter);
    line_filter_bar_->hide();
    column->addWidget(line_filter_bar_);
    connect(line_filter_field_, &QLineEdit::textChanged, this, [this] { apply_line_filter(); });
    connect(close_filter, &QToolButton::clicked, this, [this] { set_line_filter_open(false); });
    connect(line_filter_button_, &QToolButton::toggled, this, [this](bool on) { set_line_filter_open(on); });
    highlighter_ = new TextHighlighter(text_->document());
    connect(colours_button_, &QToolButton::toggled, this, [this](bool on) { set_colours(on); });
    connect(edit_button_, &QToolButton::clicked, this, [this] { start_edit(); });
    connect(whole_text_, &QToolButton::clicked, this, [this] {
        if (more_text_ && !reading_more_) {
            emit whole_text_clicked();
        }
    });
    connect(text_save_, &QToolButton::clicked, this, [this] {
        if (editing_ && !saving_text_) {
            emit text_save_clicked(edited_text());
        }
    });
    connect(edit_cancel_, &QToolButton::clicked, this, [this] { cancel_edit(); });
    connect(text_->document(), &QTextDocument::modificationChanged, this, [this] { update_image_tools(); });
    text_->installEventFilter(this);  // Ctrl+S and Escape while editing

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
    // the 3D model's own controls (C++ only), above the shared row (zoom, fit): turn and tilt, pan, standard views
    model_tools_ = new QWidget(this);
    model_tools_->setObjectName(QStringLiteral("preview-3d-tools"));
    auto* model_row = new QHBoxLayout(model_tools_);
    model_row->setContentsMargins(6, 4, 6, 0);
    model_row->setSpacing(2);
    const auto model_button = [&](mdi::Name icon, const char* tip, const char* id, std::function<void(ModelView&)> act) {
        QToolButton* b = make_button(icon, QString::fromUtf8(tip), QString::fromLatin1(id));
        model_row->addWidget(b);
        connect(b, &QToolButton::clicked, this, [this, act = std::move(act)] {
            if (content_ == Content::Model3d && model_view_ != nullptr) {
                act(*model_view_);
            }
        });
        return b;
    };
    constexpr double TURN = 15;   // degrees per click
    constexpr double PAN = 0.1;   // a tenth of the view per click
    model_button("mdi2a-axis-z-rotate-counterclockwise", "Turn left", "preview-3d-turn-left",
                 [](ModelView& v) { v.turn(-TURN); });
    model_button("mdi2a-axis-z-rotate-clockwise", "Turn right", "preview-3d-turn-right",
                 [](ModelView& v) { v.turn(TURN); });
    model_button("mdi2a-axis-x-rotate-counterclockwise", "Tilt the top away", "preview-3d-tilt-up",
                 [](ModelView& v) { v.tilt(-TURN); });
    model_button("mdi2a-axis-x-rotate-clockwise", "Tilt the top towards you", "preview-3d-tilt-down",
                 [](ModelView& v) { v.tilt(TURN); });
    model_row->addSpacing(8);
    model_button("mdi2p-pan-left", "Pan left", "preview-3d-pan-left", [](ModelView& v) { v.pan_by(-PAN, 0); });
    model_button("mdi2p-pan-right", "Pan right", "preview-3d-pan-right", [](ModelView& v) { v.pan_by(PAN, 0); });
    model_button("mdi2p-pan-up", "Pan up", "preview-3d-pan-up", [](ModelView& v) { v.pan_by(0, -PAN); });
    model_button("mdi2p-pan-down", "Pan down", "preview-3d-pan-down", [](ModelView& v) { v.pan_by(0, PAN); });
    model_row->addSpacing(8);
    QToolButton* views = make_button("mdi2c-cube-outline", QStringLiteral("Standard views"),
                                     QStringLiteral("preview-3d-views"));
    views->setPopupMode(QToolButton::InstantPopup);
    auto* views_menu = new QMenu(views);
    views_menu->setObjectName(QStringLiteral("preview-3d-views-menu"));
    const std::pair<const char*, orbit::View> standard[] = {
        {"Front", orbit::View::Front}, {"Back", orbit::View::Back}, {"Left", orbit::View::Left},
        {"Right", orbit::View::Right}, {"Top", orbit::View::Top},   {"Bottom", orbit::View::Bottom},
    };
    for (const auto& [label, view] : standard) {
        connect(views_menu->addAction(QString::fromLatin1(label)), &QAction::triggered, this, [this, view] {
            if (content_ == Content::Model3d && model_view_ != nullptr) {
                model_view_->look_from(view);
            }
        });
    }
    views_menu->addSeparator();
    connect(views_menu->addAction(QStringLiteral("3D (the starting view)")), &QAction::triggered, this, [this] {
        if (content_ == Content::Model3d && model_view_ != nullptr) {
            model_view_->reset_view();
        }
    });
    views->setMenu(views_menu);
    model_row->addWidget(views);
    model_row->addStretch(1);
    model_tools_->hide();
    column->addWidget(model_tools_);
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
    connect(markdown_button_, &QToolButton::clicked, this, [this](bool on) { set_markdown_rendered(on); });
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
    markdown_view_->viewport()->installEventFilter(this);  // the same zoom steps as the text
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
    const bool model = content_ == Content::Model3d;
    model_tools_->setVisible(model);  // the 3D controls; turning is there, not on the picture's rotate buttons
    button(QStringLiteral("preview-rotate-left"))->setVisible(!model);
    button(QStringLiteral("preview-rotate-right"))->setVisible(!model);
    // 100% means nothing for a 3D view
    button(QStringLiteral("preview-actual"))->setEnabled(!model && content_ != Content::Message);
    wrap_->setVisible(content_ == Content::Text);  // rendered Markdown always wraps
    const bool text = content_ == Content::Text;
    show_line_filter_bar(line_filter_wanted_ && text);
    line_filter_button_->setVisible(text);
    {
        const QSignalBlocker quiet(line_filter_button_);
        line_filter_button_->setChecked(line_filter_open());
    }
    colours_button_->setVisible(text && (log_file_ || language_ != nullptr));
    {
        const QSignalBlocker quiet(colours_button_);
        colours_button_->setChecked(colours_);
    }
    const QString what = log_file_ ? QStringLiteral("Log colours")
                         : language_ != nullptr
                             ? QStringLiteral("%1 colours").arg(QString::fromUtf8(syntax::name(*language_)))
                             : QStringLiteral("Colours");
    colours_button_->setToolTip(what + (colours_ ? QStringLiteral(": on") : QStringLiteral(": off")));
    whole_text_->setVisible((text || content_ == Content::Markdown) && more_text_ && !editing_);
    whole_text_->setEnabled(!reading_more_);
    whole_text_->setToolTip(reading_more_ ? QStringLiteral("Reading the rest of the file\u2026")
                                          : QStringLiteral("Show the whole file"));
    edit_button_->setVisible(text && !editing_);
    edit_button_->setEnabled(editable_);
    edit_button_->setToolTip(!editable_ ? (edit_why_not_.isEmpty() ? QStringLiteral("This file can't be edited here")
                                                                    : edit_why_not_)
                                        : QStringLiteral("Edit"));
    text_save_->setVisible(text && editing_);
    text_save_->setEnabled(!saving_text_ && has_unsaved_edits());
    edit_cancel_->setVisible(text && editing_);
    edit_cancel_->setEnabled(editing_ && !saving_text_);
    markdown_button_->setEnabled(!editing_);
    markdown_button_->setVisible(markdown_);
    {
        const QSignalBlocker quiet(markdown_button_);
        markdown_button_->setChecked(markdown_ && content_ == Content::Markdown);
    }
    const QString markdown_tip = content_ == Content::Markdown ? QStringLiteral("Show as text") : QStringLiteral("Show rendered");
    markdown_button_->setToolTip(markdown_tip);
    markdown_button_->setText(markdown_tip);
    markdown_button_->setAccessibleName(markdown_tip);
    find_button_->setVisible(content_ == Content::Text);
    show_find_bar(find_wanted_ && content_ == Content::Text);
    for (QToolButton* b : image_tools_) {
        b->setEnabled((picture && !saving_) || model);
        b->setToolTip(model ? (b == button(QStringLiteral("preview-rotate-left")) ? QStringLiteral("Turn left")
                                                                                  : QStringLiteral("Turn right"))
                            : b->text());
    }
    save_->setEnabled(picture && rotation_ != 0 && save_possible_ && !saving_);
    save_->setToolTip(model ? QStringLiteral("A view of a 3D model can't be saved")
                      : picture && !save_possible_ && !save_why_not_.isEmpty() ? save_why_not_
                                                                               : QStringLiteral("Save the turned picture"));
}

void PreviewPane::rotate(int quarters) {
    if (content_ == Content::Model3d && model_view_ != nullptr) {
        model_view_->turn(45.0 * quarters);  // the model turns about its vertical axis, an eighth at a time
        return;
    }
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
    markdown_ = false;
    reset_text_file();
    stop_video();
    release_pdf();
    release_model();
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
    markdown_ = false;
    reset_text_file();
    stop_video();
    release_pdf();
    release_model();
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
    markdown_ = false;
    reset_text_file();
    stop_video();
    release_pdf();
    release_model();
    content_ = Content::Text;
    image_ = QImage();
    canvas_->set_image(QImage());
    // another file: its lines all show; the line filter (term and bar) is for the file it was set on
    line_filter_wanted_ = false;
    {
        const QSignalBlocker quiet(line_filter_field_);
        line_filter_field_->clear();
    }
    line_filter_count_->clear();
    if (line_filter_field_->hasFocus()) {
        text_->setFocus(Qt::OtherFocusReason);
    }
    line_filter_bar_->hide();
    text_->setPlainText(text);
    stack_->setCurrentWidget(text_);
    original_ = QImage();
    rotation_ = 0;
    set_info({}, {});
    set_tools_enabled(true);
    full_text_ = text;
    apply_line_filter();          // the lines the filter shows (all of them without a term)
    show_find_bar(find_wanted_);  // the same term in the new text; the focus stays where it is
    fitting_ = false;
    set_zoom(text_zoom_);  // the size the last text was read at
    text_->horizontalScrollBar()->setValue(0);
    text_->verticalScrollBar()->setValue(0);
}

void PreviewPane::show_document(const QString& html, const QString& plain) {
    show_text(plain);
    markdown_ = true;
    document_ = true;
    markdown_button_->setIcon(mdi::for_category(file_types::Category::Word));
    markdown_view_->document()->setHtml(html);
    set_markdown_rendered(markdown_rendered_);
}

void PreviewPane::show_markdown(const QString& source) {
    show_text(source);
    markdown_ = true;
    document_ = false;
    markdown_button_->setIcon(mdi::icon_named("mdi2l-language-markdown-outline"));
    markdown_view_->document()->setMarkdown(source, QTextDocument::MarkdownDialectGitHub);
    set_markdown_rendered(markdown_rendered_);
}

void PreviewPane::set_markdown_rendered(bool rendered) {
    if (!markdown_) {
        return;
    }
    markdown_rendered_ = rendered;
    content_ = rendered ? Content::Markdown : Content::Text;
    stack_->setCurrentWidget(rendered ? static_cast<QWidget*>(markdown_view_) : static_cast<QWidget*>(text_));
    if (rendered) {
        markdown_view_->verticalScrollBar()->setValue(0);
    }
    update_image_tools();  // the find bar and word wrap are for the text
    apply_zoom();
}

void PreviewPane::show_video(const QUrl& file) {
    markdown_ = false;
    reset_text_file();
    stop_video();
    release_pdf();
    release_model();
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
    markdown_ = false;
    reset_text_file();
    stop_video();
    release_pdf();
    release_model();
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

void PreviewPane::show_model(std::shared_ptr<const model3mf::Scene> scene) {
    markdown_ = false;
    reset_text_file();
    stop_video();
    release_pdf();
    if (model_view_ == nullptr) {
        // made on first use (it draws through the graphics card in a native child window of its own)
        model_view_ = new ModelView(stack_);
        stack_->addWidget(model_view_);
        connect(model_view_, &ModelView::failed, this, [this] {
            if (content_ == Content::Model3d) {
                emit model_failed();
            }
        });
    }
    content_ = Content::Model3d;
    image_ = QImage();
    original_ = QImage();
    rotation_ = 0;
    text_->clear();
    canvas_->set_image(QImage());
    set_info({}, {});
    model_view_->set_scene(std::move(scene));
    stack_->setCurrentWidget(model_view_);
    set_tools_enabled(true);
    fitting_ = true;
    zoom_ = 1;
}

void PreviewPane::release_model() {
    if (model_view_ != nullptr && model_view_->has_scene()) {
        model_view_->clear();  // its buffers on the card go too
    }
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

QString PreviewPane::current_text() const {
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
    const QString base = editing_ ? current_text() : full_text_;
    working_ = base;
    QString shown = base;
    QString count;
    view_filtered_ = line_filtered();
    view_lines_.clear();
    view_shown_.clear();
    if (view_filtered_) {
        view_lines_ = preview::split_lines(base.toStdString());
        view_shown_ = preview::matching_lines(view_lines_, preview::LineMatcher(line_filter_field_->text().toStdString()));
        std::vector<std::string> lines;
        lines.reserve(view_shown_.size());
        for (const std::size_t i : view_shown_) {
            lines.push_back(view_lines_[i]);
        }
        shown = QString::fromStdString(preview::join_lines(lines));
        count = QStringLiteral("%1 of %2 lines").arg(view_shown_.size()).arg(preview::line_count(view_lines_));
    }
    line_filter_count_->setText(count);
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
    log_file_ = log;
    update_highlighter();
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
    if (content_ != Content::Text || !editable_ || editing_) {
        return;
    }
    editing_ = true;  // also while filtered: the save merges the shown lines back into the whole text
    working_ = full_text_;
    text_->setReadOnly(false);
    text_->document()->setModified(false);
    text_->window()->activateWindow();  // typing needs the window (the floating preview hands it back otherwise)
    text_->setFocus(Qt::OtherFocusReason);
    update_image_tools();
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
    working_ = full_text_;
    apply_line_filter();  // the file's text again, filtered as before
    update_image_tools();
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
    if (markdown_) {
        markdown_view_->document()->setMarkdown(saved, QTextDocument::MarkdownDialectGitHub);
    }
    apply_line_filter();
    update_image_tools();
    emit edit_ended();
}

void PreviewPane::set_more_text(bool more, bool reading) {
    more_text_ = more;
    reading_more_ = more && reading;
    update_image_tools();
}

void PreviewPane::append_text(const QString& more, qsizetype drop) {
    if ((content_ != Content::Text && content_ != Content::Markdown) || editing_) {
        return;
    }
    drop = std::clamp<qsizetype>(drop, 0, full_text_.size());
    full_text_.chop(drop);
    full_text_ += more;
    working_ = full_text_;
    if (markdown_ && !document_) {
        QScrollBar* bar = markdown_view_->verticalScrollBar();
        const int at = bar->value();
        markdown_view_->document()->setMarkdown(full_text_, QTextDocument::MarkdownDialectGitHub);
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
        QTextDocument* doc = text_->document();
        const bool undo = doc->isUndoRedoEnabled();
        doc->setUndoRedoEnabled(false);  // nobody undoes reading
        QTextCursor end(doc);
        end.movePosition(QTextCursor::End);
        if (drop > 0) {
            end.movePosition(QTextCursor::Left, QTextCursor::KeepAnchor, static_cast<int>(drop));
        }
        end.insertText(more);  // replaces the note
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
    const bool was_editing = editing_;
    editing_ = false;
    saving_text_ = false;
    editable_ = false;
    edit_why_not_.clear();
    log_file_ = false;
    language_ = nullptr;
    full_text_.clear();
    working_.clear();
    more_text_ = false;
    reading_more_ = false;
    view_filtered_ = false;
    view_lines_.clear();
    view_shown_.clear();
    text_->setReadOnly(true);
    text_->document()->setModified(false);
    highlighter_->configure(false, false, nullptr);
    if (was_editing) {
        emit edit_ended();
    }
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
    return content_ == Content::Text || content_ == Content::Markdown ? text_->toPlainText() : QString();
}

QString PreviewPane::message() const {
    return content_ == Content::Message ? message_->text() : QString();
}

double PreviewPane::text_point_size() const {
    return text_->font().pointSizeF();
}

QScrollBar* PreviewPane::h_bar() const {
    if (content_ == Content::Markdown) {
        return markdown_view_->horizontalScrollBar();
    }
    if (content_ == Content::Pdf) {
        return pdf_view_->horizontalScrollBar();
    }
    return content_ == Content::Text ? text_->horizontalScrollBar() : scroll_->horizontalScrollBar();
}

QScrollBar* PreviewPane::v_bar() const {
    if (content_ == Content::Markdown) {
        return markdown_view_->verticalScrollBar();
    }
    if (content_ == Content::Pdf) {
        return pdf_view_->verticalScrollBar();
    }
    return content_ == Content::Text ? text_->verticalScrollBar() : scroll_->verticalScrollBar();
}

QWidget* PreviewPane::image_viewport() const {
    if (content_ == Content::Model3d && model_view_ != nullptr) {
        return model_view_;
    }
    return scroll_->viewport();
}

QSize PreviewPane::canvas_size() const {
    return canvas_->size();
}

void PreviewPane::zoom_by(double factor) {
    if (content_ == Content::Model3d && model_view_ != nullptr) {
        model_view_->zoom_by(factor);
        fitting_ = false;
        zoom_ = model_view_->camera().zoom;
        return;
    }
    set_zoom(zoom_ * factor);
}

void PreviewPane::set_zoom(double zoom) {
    if (content_ == Content::Model3d && model_view_ != nullptr) {
        zoom_by(zoom / std::max(1e-9, model_view_->camera().zoom));
        return;
    }
    fitting_ = false;
    zoom_ = pv::clamp_zoom(zoom);
    apply_zoom();
}

void PreviewPane::fit_to_window() {
    if (content_ == Content::Markdown) {
        set_zoom(1);
        return;
    }
    if (content_ == Content::Model3d && model_view_ != nullptr) {
        model_view_->reset_view();  // the whole model from the starting view
        fitting_ = true;
        zoom_ = 1;
        return;
    }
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
    } else if (content_ == Content::Markdown) {
        text_zoom_ = zoom_;
        QFont f = markdown_view_->document()->defaultFont();
        f.setPointSizeF(pv::TEXT_POINTS * zoom_);  // the headings keep their sizes relative to it
        markdown_view_->document()->setDefaultFont(f);
    } else if (content_ == Content::Text) {
        text_zoom_ = zoom_;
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
    } else if (watched == line_filter_field_ && event->type() == QEvent::KeyPress) {
        auto* k = static_cast<QKeyEvent*>(event);
        if (k->key() == Qt::Key_Escape && k->modifiers() == Qt::NoModifier) {
            set_line_filter_open(false);
            return true;
        }
    } else if (watched == text_ && editing_ && event->type() == QEvent::KeyPress) {
        auto* k = static_cast<QKeyEvent*>(event);
        if (k->matches(QKeySequence::Save)) {
            text_save_->click();
            return true;
        }
        if (k->key() == Qt::Key_Escape && k->modifiers() == Qt::NoModifier) {
            cancel_edit();  // asks first when there are changes; never closes the preview over an edit
            return true;
        }
    } else if (watched == text_ && editing_ && event->type() == QEvent::ShortcutOverride) {
        auto* k = static_cast<QKeyEvent*>(event);
        if (k->matches(QKeySequence::Save) || k->key() == Qt::Key_Escape) {
            event->accept();  // ours, not a window shortcut's
            return true;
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
    } else if (watched == text_->viewport() || watched == markdown_view_->viewport()) {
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
