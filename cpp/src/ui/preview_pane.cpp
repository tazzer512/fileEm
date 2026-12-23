#include "ui/preview_pane.h"

#include <QApplication>
#include <QBuffer>
#include <QDateTime>
#include <QFontDatabase>
#include <QFormLayout>
#include <QFrame>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLocale>
#include <QMenu>
#include <QMouseEvent>
#include <QPdfDocument>
#include <QPdfView>
#include <QPushButton>
#include <QScreen>
#include <QSignalBlocker>
#include <QTransform>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <algorithm>
#include <tuple>
#include <utility>

#include "core/file_types.h"
#include "core/preview_lines.h"
#include "core/preview_zoom.h"
#include "core/syntax.h"
#include "core/text_check.h"
#include "ui/archive_view.h"
#include "ui/audio_view.h"
#include "ui/dialogs.h"
#include "ui/image_canvas.h"
#include "ui/mdi.h"
#include "ui/model_view.h"
#include "ui/qt_text.h"
#include "ui/rendered_view.h"
#include "ui/text_highlighter.h"
#include "ui/video_view.h"

namespace fileem::ui {

namespace pv = fileem::preview_view;

QToolButton* PreviewPane::make_button(mdi::Name icon, const QString& tip, const QString& id) {
    auto* b = new QToolButton(this);
    b->setText(tip);
    b->setIcon(mdi::icon(icon));  // the preview's tools are icon buttons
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
    message_page_ = new QWidget(stack_);
    message_ = new QLabel(message_page_);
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
    markdown_view_ = new RenderedView(stack_);
    markdown_view_->setObjectName(QStringLiteral("preview-markdown-view"));
    auto* message_column = new QVBoxLayout(message_page_);
    message_column->setContentsMargins(0, 0, 0, 0);
    message_offer_ = new QWidget(message_page_);
    auto* offer = new QHBoxLayout(message_offer_);
    offer->setContentsMargins(0, 0, 0, 0);
    offer->addStretch(1);
    for (const auto& [label, id, view] : {std::tuple{"Show as text", "preview-as-text", preview::ViewAs::Text},
                                          std::tuple{"Show raw", "preview-as-raw", preview::ViewAs::Raw}}) {
        auto* b = new QPushButton(QString::fromLatin1(label), message_offer_);
        b->setObjectName(QString::fromLatin1(id));
        b->setAutoDefault(false);
        b->setFocusPolicy(Qt::TabFocus);  // the keys keep driving the file list
        offer->addWidget(b);
        connect(b, &QPushButton::clicked, this, [this, view = view] { emit view_as_chosen(view); });
    }
    offer->addStretch(1);
    message_offer_->hide();
    message_column->addStretch(1);
    message_column->addWidget(message_);
    message_column->addWidget(message_offer_);
    message_column->addStretch(1);
    stack_->addWidget(message_page_);
    stack_->addWidget(scroll_);
    stack_->addWidget(text_);
    stack_->addWidget(markdown_view_);
    archive_view_ = new ArchiveView(stack_);
    stack_->addWidget(archive_view_);
    pdf_ = new QPdfDocument(this);
    pdf_view_ = new QPdfView(stack_);
    pdf_view_->setObjectName(QStringLiteral("preview-pdf"));
    pdf_view_->setFrameShape(QFrame::NoFrame);
    pdf_view_->setPageMode(QPdfView::PageMode::MultiPage);
    pdf_view_->setZoomMode(QPdfView::ZoomMode::Custom);
    pdf_view_->setDocument(pdf_);
    stack_->addWidget(pdf_view_);
    audio_ = new AudioView(stack_);
    stack_->addWidget(audio_);
    connect(audio_, &AudioView::facts_changed, this, [this] {
        if (content_ == Content::Audio) {
            emit audio_facts_changed();
        }
    });
    connect(audio_, &AudioView::failed, this, [this](const QString& error) {
        if (content_ == Content::Audio) {
            emit audio_failed(error);
        }
    });
    connect(audio_, &AudioView::visual_changed, this, &PreviewPane::visual_changed);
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
    view_as_button_ = make_button("mdi2f-file-eye-outline", QStringLiteral("Show as…"), QStringLiteral("preview-show-as"));
    view_as_button_->setPopupMode(QToolButton::InstantPopup);
    auto* view_as_menu = new QMenu(view_as_button_);
    view_as_menu->setObjectName(QStringLiteral("preview-show-as-menu"));
    view_as_button_->setMenu(view_as_menu);
    connect(view_as_menu, &QMenu::aboutToShow, this, [this] { this->view_as_menu(); });
    view_as_button_->hide();
    row->addWidget(view_as_button_);
    edit_button_ = make_button("mdi2p-pencil-outline", QStringLiteral("Edit"), QStringLiteral("preview-edit"));
    row->addWidget(edit_button_);
    text_save_ = make_button("mdi2c-content-save", QStringLiteral("Save (Ctrl+S)"), QStringLiteral("preview-text-save"));
    row->addWidget(text_save_);
    edit_cancel_ = make_button("mdi2c-close", QStringLiteral("Cancel editing"), QStringLiteral("preview-edit-cancel"));
    row->addWidget(edit_cancel_);
    // formatting JSON, XML, YAML and .properties: a menu, built for the state when it opens
    format_button_ = make_button("mdi2c-code-braces", QStringLiteral("Format"), QStringLiteral("preview-format"));
    format_button_->setPopupMode(QToolButton::InstantPopup);
    format_button_->setMenu(format_menu());
    format_button_->hide();
    row->addWidget(format_button_);
    line_filter_button_ = make_button("mdi2f-filter-outline", QStringLiteral("Show only lines with\u2026"),
                                      QStringLiteral("preview-line-filter"));
    line_filter_button_->setCheckable(true);
    row->addWidget(line_filter_button_);
    // the log level box: its items' data is the level's index in preview::Severity, -1 for All
    log_level_box_ = new QComboBox(tools);
    log_level_box_->setObjectName(QStringLiteral("preview-log-level"));
    log_level_box_->setToolTip(QStringLiteral("Show only the lines at this level"));
    log_level_box_->setFocusPolicy(Qt::TabFocus);
    log_level_box_->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    log_level_box_->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);  // as wide as its longest item, no wider
    log_level_box_->addItem(QStringLiteral("All"), -1);
    for (const auto& [name, level] : {std::pair{"Fatal", preview::Severity::Fatal}, std::pair{"Error", preview::Severity::Error},
                                      std::pair{"Warning", preview::Severity::Warning}, std::pair{"Info", preview::Severity::Info},
                                      std::pair{"Debug", preview::Severity::Debug}, std::pair{"Trace", preview::Severity::Trace}}) {
        log_level_box_->addItem(QString::fromLatin1(name), static_cast<int>(level));
    }
    log_level_box_->hide();
    row->addWidget(log_level_box_);
    log_level_count_ = new QLabel(tools);
    log_level_count_->setObjectName(QStringLiteral("preview-log-level-count"));
    log_level_count_->setForegroundRole(QPalette::PlaceholderText);
    log_level_count_->hide();
    row->addWidget(log_level_count_);
    connect(log_level_box_, &QComboBox::currentIndexChanged, this, [this] {
        const int v = log_level_box_->currentData().toInt();
        set_log_level(v < 0 ? std::nullopt : std::optional(static_cast<preview::Severity>(v)));
    });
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
    // the check bar: "Valid JSON", or the first problem with a link to it
    check_bar_ = new QWidget(this);
    check_bar_->setObjectName(QStringLiteral("preview-check-bar"));
    auto* check_row = new QHBoxLayout(check_bar_);
    check_row->setContentsMargins(8, 3, 8, 3);
    check_label_ = new QLabel(check_bar_);
    check_label_->setObjectName(QStringLiteral("preview-check"));
    check_label_->setTextFormat(Qt::RichText);
    check_label_->setTextInteractionFlags(Qt::LinksAccessibleByMouse | Qt::LinksAccessibleByKeyboard);
    check_label_->setWordWrap(true);
    check_row->addWidget(check_label_, 1);
    check_bar_->hide();
    column->addWidget(check_bar_);
    connect(check_label_, &QLabel::linkActivated, this, [this] { go_to_problem(); });
    check_timer_.setSingleShot(true);
    connect(&check_timer_, &QTimer::timeout, this, [this] { run_check(); });
    // a change of the shown text while editing: checked again once typing pauses
    connect(text_->document(), &QTextDocument::contentsChange, this, [this](int, int removed, int added) {
        if (editing_ && check_kind_ && (removed > 0 || added > 0)) {
            schedule_check(400);
        }
    });
    connect(find_field_, &QLineEdit::textChanged, this, [this](const QString& term) { find(term); });
    connect(previous, &QToolButton::clicked, this, [this] { find_next(true); });
    connect(next, &QToolButton::clicked, this, [this] { find_next(false); });
    connect(close_find, &QToolButton::clicked, this, [this] { set_find_open(false); });
    connect(find_button_, &QToolButton::toggled, this, [this](bool on) { set_find_open(on); });
    // the 3D model's own controls, above the shared row (zoom, fit): turn and tilt, pan, standard views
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
    // turning and saving the turned picture are for pictures only (asked for 2026-12-08: not on text and the rest)
    button(QStringLiteral("preview-rotate-left"))->setVisible(picture);
    button(QStringLiteral("preview-rotate-right"))->setVisible(picture);
    save_->setVisible(picture);
    // 100% means nothing for a 3D view
    button(QStringLiteral("preview-actual"))->setEnabled(!model && content_ != Content::Message && content_ != Content::Audio);
    wrap_->setVisible(content_ == Content::Text);  // rendered Markdown always wraps
    const bool text = content_ == Content::Text;
    show_line_filter_bar(line_filter_wanted_ && text);
    line_filter_button_->setVisible(text);
    {
        const QSignalBlocker quiet(line_filter_button_);
        line_filter_button_->setChecked(line_filter_open());
    }
    colours_button_->setVisible(text && (log_file_ || language_ != nullptr));
    log_level_box_->setVisible(text && log_file_);
    format_button_->setVisible(text && check_kind_.has_value());
    format_button_->setEnabled(!view_filtered_ && !saving_text_);
    format_button_->setToolTip(view_filtered_ ? QStringLiteral("Show every line to format")
                                              : QStringLiteral("Format"));
    check_bar_->setVisible(text && check_kind_.has_value());
    log_level_count_->setVisible(text && log_file_ && !log_level_count_->text().isEmpty());
    {
        const QSignalBlocker quiet(colours_button_);
        colours_button_->setChecked(colours_);
    }
    const QString what = log_file_ ? QStringLiteral("Log colours")
                         : language_ != nullptr
                             ? QStringLiteral("%1 colours").arg(QString::fromUtf8(syntax::name(*language_)))
                             : QStringLiteral("Colours");
    colours_button_->setToolTip(what + (colours_ ? QStringLiteral(": on") : QStringLiteral(": off")));
    const bool readable = text || content_ == Content::Markdown || content_ == Content::Message;
    view_as_button_->setVisible(view_as_offered_ && readable);
    view_as_button_->setEnabled(!editing_);
    view_as_button_->setToolTip(view_as_ == preview::ViewAs::Auto
                                    ? QStringLiteral("Show as…")
                                    : QStringLiteral("Shown as: %1").arg(QString::fromLatin1(preview::view_name(view_as_))));
    message_offer_->setVisible(view_as_offered_ && content_ == Content::Message);
    edit_button_->setVisible(text && !editing_);
    edit_button_->setEnabled(editable_ && !view_cut_);
    edit_button_->setToolTip(editable_ && view_cut_ ? QStringLiteral("A line of this text is too long to edit here")
                             : !editable_ ? (edit_why_not_.isEmpty() ? QStringLiteral("This file can't be edited here")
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
    const QString markdown_tip = content_ == Content::Markdown ? QStringLiteral("Show as text") : rendered_tip_;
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

void PreviewPane::set_view_as(preview::ViewAs current, bool offered, bool java) {
    view_as_ = current;
    view_as_offered_ = offered;
    view_as_java_ = java;
    update_image_tools();
}

QMenu* PreviewPane::view_as_menu() {
    using preview::ViewAs;
    QMenu* menu = view_as_button_->menu();
    menu->clear();
    const auto add = [&](ViewAs view) {
        QAction* a = menu->addAction(QString::fromLatin1(preview::view_name(view)));
        a->setCheckable(true);
        a->setChecked(view == view_as_);
        connect(a, &QAction::triggered, this, [this, view] { emit view_as_chosen(view); });
    };
    menu->addSection(QStringLiteral("Show as"));
    add(ViewAs::Auto);
    menu->addSeparator();
    add(ViewAs::Text);
    add(ViewAs::Raw);
    menu->addSeparator();
    if (view_as_java_) {
        add(ViewAs::Java);
    }
    for (const ViewAs view : {ViewAs::Certificate, ViewAs::Json, ViewAs::Log, ViewAs::Markdown, ViewAs::Properties,
                              ViewAs::Xml, ViewAs::Yaml}) {
        add(view);
    }
    return menu;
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
    stop_media();
    release_pdf();
    release_model();
    content_ = Content::Message;
    image_ = QImage();
    canvas_->set_image(QImage());
    text_->clear();
    message_->setText(message);
    stack_->setCurrentWidget(message_page_);
    original_ = QImage();
    rotation_ = 0;
    set_info({}, {});
    set_tools_enabled(false);
}

void PreviewPane::show_archive(std::shared_ptr<const archive_tree::Tree> tree, const QString& text,
                               const QString& extract_why_not) {
    show_message(QString());
    message_->clear();
    content_ = Content::Archive;
    archive_view_->set_tree(std::move(tree), text, extract_why_not);
    stack_->setCurrentWidget(archive_view_);
}

void PreviewPane::show_image(const QImage& image) {
    markdown_ = false;
    reset_text_file();
    stop_media();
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
    stop_media();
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
    text_->setPlainText(view_of(text));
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

void PreviewPane::show_document(const QString& html, const QString& plain, file_types::Category icon,
                                const char* icon_name, const QString& rendered_tip) {
    show_text(plain);
    markdown_ = true;
    document_ = true;
    rendered_tip_ = rendered_tip;
    // Word, Presentation or Spreadsheet; a certificate's own icon
    markdown_button_->setIcon(icon_name != nullptr ? mdi::icon_named(icon_name) : mdi::for_category(icon));
    markdown_view_->show_html(html);
    set_markdown_rendered(markdown_rendered_);
}

void PreviewPane::show_markdown(const QString& source) {
    show_text(source);
    markdown_ = true;
    document_ = false;
    rendered_tip_ = QStringLiteral("Show rendered");
    markdown_button_->setIcon(mdi::icon_named("mdi2l-language-markdown-outline"));
    markdown_view_->show_markdown(source);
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

PreviewPane::~PreviewPane() {
    check_job_.cancel();
    format_job_.cancel();
    // The views are deleted after this object's own members: what they still say then (a PDF document tells that it
    // closes) must not reach it any more.
    for (QObject* child : findChildren<QObject*>()) {
        child->disconnect(this);
    }
}

QString PreviewPane::text() const {
    if (content_ == Content::Archive) {
        return archive_view_->text();
    }
    return content_ == Content::Text || content_ == Content::Markdown ? text_->toPlainText() : QString();
}

QString PreviewPane::message() const {
    return content_ == Content::Message ? message_->text() : QString();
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
        if (is_indent_key(*k)) {
            indent_edit(k->key() == Qt::Key_Backtab || (k->modifiers() & Qt::ShiftModifier));
            return true;
        }
    } else if (watched == text_ && editing_ && event->type() == QEvent::ShortcutOverride) {
        auto* k = static_cast<QKeyEvent*>(event);
        if (k->matches(QKeySequence::Save) || k->key() == Qt::Key_Escape || is_indent_key(*k)) {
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
