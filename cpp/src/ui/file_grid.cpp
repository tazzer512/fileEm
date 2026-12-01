#include "ui/file_grid.h"

#include <QApplication>
#include <QContextMenuEvent>
#include <QFontMetrics>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QStyle>
#include <QTextLayout>
#include <algorithm>
#include <cmath>

#include "core/formats.h"
#include "core/marquee.h"
#include "ui/dnd.h"
#include "ui/qt_text.h"
#include "ui/mdi.h"
#include "ui/mac_keys.h"

namespace fileem::ui {

namespace {

constexpr int kInset = 4;
constexpr int kGap = 8;
constexpr double kDragThreshold = 4;

}  // namespace

FileGrid::FileGrid(FileTable& table, Thumbnails& thumbnails, QWidget* parent)
    : QWidget(parent), table_(table), model_(table.list_model()), thumbnails_(thumbnails) {
    setObjectName(QStringLiteral("file-grid"));
    setFocusPolicy(Qt::StrongFocus);
    setAcceptDrops(true);
    setAutoFillBackground(false);
    bar_ = new QScrollBar(Qt::Vertical, this);
    bar_->hide();
    connect(bar_, &QScrollBar::valueChanged, this, [this] {
        update();
        want_thumbnails();
    });
    autoscroll_.setInterval(16);
    connect(&autoscroll_, &QTimer::timeout, this, [this] { band_step(); });
    connect(&model_, &QAbstractItemModel::modelReset, this, [this] { items_changed(); });
    connect(&model_, &QAbstractItemModel::rowsInserted, this, [this] { items_changed(); });
    connect(&model_, &QAbstractItemModel::rowsRemoved, this, [this] { items_changed(); });
    connect(table_.selectionModel(), &QItemSelectionModel::selectionChanged, this, [this] { update(); });
    connect(table_.selectionModel(), &QItemSelectionModel::currentChanged, this, [this] { update(); });
    relayout();
}

FileGrid::~FileGrid() {
    thumbnails_.forget(this);
}

// ---- mode and size ----

void FileGrid::set_mode(view::Mode mode) {
    if (mode == mode_ || mode == view::Mode::Details) {
        return;
    }
    mode_ = mode;
    bar_->setValue(0);
    list_col_ = -1;
    relayout();
    update();
}

void FileGrid::set_size_steps(double steps) {
    const int before = icon_px();
    steps_ = steps;
    if (icon_px() == before) {
        return;
    }
    relayout();
    update();
    const int lead = table_.focused_row();
    if (lead >= 0) {
        ensure_visible(lead);
    }
}

void FileGrid::items_changed() {
    list_col_ = -1;
    anchor_ = -1;  // a Shift range starts from the focus until an item is clicked again
    // A refresh during a press: the pressed row number means another file now, so the release selects
    // nothing (and no drag starts from it); a box finds the rows it started from again by path.
    pressed_ = -1;
    deferred_select_ = false;
    drag_armed_ = false;
    if (band_armed_) {
        band_base_ = table_.rows_showing(band_base_paths_);
        band_hits_valid_ = false;
    }
    relayout();
    update();
}

// ---- geometry ----

double FileGrid::measure_list_column() const {
    // only the roughly widest names are measured: measuring every name of a big folder costs too much
    std::vector<std::string> names;
    names.reserve(static_cast<std::size_t>(count()));
    for (int r = 0; r < count(); ++r) {
        names.push_back(model_.entry(r).name());
    }
    const QFontMetrics fm(font());
    double widest = 0;
    for (const std::string& n : grid::names_to_measure(names)) {
        widest = std::max(widest, static_cast<double>(fm.horizontalAdvance(qstr(n))));
    }
    return grid::list_width(widest);
}

void FileGrid::relayout() {
    const double bar = style()->pixelMetric(QStyle::PM_ScrollBarExtent, nullptr, this);
    if (mode_ == view::Mode::List && list_col_ < 0) {
        list_col_ = measure_list_column();
    }
    layout_ = grid::Layout::compute(mode_, icon_px(), width(), height(), static_cast<std::size_t>(count()),
                                    list_col_ < 0 ? 200 : list_col_, bar);
    const double max = layout_.max_scroll();
    bar_->setOrientation(columns() ? Qt::Horizontal : Qt::Vertical);
    if (columns()) {
        bar_->setGeometry(0, static_cast<int>(height() - bar), static_cast<int>(layout_.view_w), static_cast<int>(bar));
    } else {
        bar_->setGeometry(static_cast<int>(width() - bar), 0, static_cast<int>(bar), static_cast<int>(layout_.view_h));
    }
    bar_->setRange(0, static_cast<int>(std::ceil(max)));
    bar_->setPageStep(std::max(1, static_cast<int>(layout_.view_along() * 0.9)));
    bar_->setSingleStep(std::max(1, static_cast<int>(layout_.along())));
    bar_->setVisible(max > 0);
    bar_->raise();
    want_thumbnails();
}

QRect FileGrid::item_rect(int row) const {
    const auto [x, y] = layout_.slot(static_cast<std::size_t>(row));
    const double off = offset();
    return QRect(static_cast<int>(columns() ? x - off : x), static_cast<int>(columns() ? y : y - off),
                 static_cast<int>(layout_.cell_w), static_cast<int>(layout_.cell_h));
}

int FileGrid::index_at(const QPoint& pos) const {
    if (pos.x() < 0 || pos.y() < 0 || pos.x() >= layout_.view_w || pos.y() >= layout_.view_h) {
        return -1;
    }
    const auto i = layout_.index_at(pos.x() + (columns() ? offset() : 0), pos.y() + (columns() ? 0 : offset()));
    return i ? static_cast<int>(*i) : -1;
}

std::vector<int> FileGrid::visible_indices() const {
    std::vector<int> out;
    const auto [first, last] = layout_.visible(offset());
    for (long i = first; i <= last; ++i) {
        out.push_back(static_cast<int>(i));
    }
    return out;
}

void FileGrid::ensure_visible(int row) {
    if (row < 0 || row >= count()) {
        return;
    }
    bar_->setValue(static_cast<int>(layout_.offset_to_show(static_cast<std::size_t>(row), offset())));
}

void FileGrid::scroll_to_start() {
    bar_->setValue(0);
}

QPoint FileGrid::center_of(int row) {
    ensure_visible(row);
    return item_rect(row).center();
}

const QImage* FileGrid::thumbnail(int row) const {
    if (row < 0 || row >= count() || icon_px() < view::kThumbnailMin) {
        return nullptr;
    }
    return thumbnails_.find(model_.entry(row), icon_px());
}

void FileGrid::want_thumbnails() {
    if (!isVisible()) {
        thumbnails_.forget(this);  // a grid nobody sees (Details, a background tab) asks for nothing
        return;
    }
    const auto [first, last] = layout_.visible(offset());
    if (std::make_pair(first, last) != wanted_) {
        wanted_ = {first, last};
        if (last >= first) {
            seen_.emplace_back(first, last);
            if (seen_.size() > 10000) {
                seen_.erase(seen_.begin(), seen_.begin() + 5000);
            }
        }
    }
    if (icon_px() < view::kThumbnailMin || last < first) {
        thumbnails_.forget(this);
        return;
    }
    std::vector<FileEntry> entries;
    entries.reserve(static_cast<std::size_t>(last - first + 1));
    for (long i = first; i <= last; ++i) {
        entries.push_back(model_.entry(static_cast<int>(i)));
    }
    QPointer<FileGrid> self(this);
    thumbnails_.want(this, entries, icon_px(), [self] {
        if (self) {
            self->want_thumbnails();  // a stopped decode that is wanted again starts over
            self->update();
        }
    });
}

// ---- painting ----

namespace {

QStringList wrapped(const QString& text, const QFont& font, int width, int max_lines) {
    QStringList lines;
    if (width <= 0 || text.isEmpty()) {
        return lines;
    }
    QTextLayout layout(text, font);
    QTextOption option;
    option.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    layout.setTextOption(option);
    std::vector<std::pair<int, int>> pieces;
    layout.beginLayout();
    for (;;) {
        QTextLine line = layout.createLine();
        if (!line.isValid()) {
            break;
        }
        line.setLineWidth(width);
        pieces.emplace_back(line.textStart(), line.textLength());
    }
    layout.endLayout();
    const QFontMetrics fm(font);
    for (std::size_t i = 0; i < pieces.size(); ++i) {
        if (static_cast<int>(i) == max_lines - 1 && static_cast<int>(pieces.size()) > max_lines) {
            lines << fm.elidedText(text.mid(pieces[i].first).trimmed(), Qt::ElideRight, width);
            break;
        }
        lines << text.mid(pieces[i].first, pieces[i].second).trimmed();
        if (static_cast<int>(lines.size()) == max_lines) {
            break;
        }
    }
    return lines;
}

}  // namespace

void FileGrid::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.fillRect(rect(), palette().color(QPalette::Base));
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    p.setRenderHint(QPainter::Antialiasing);
    if (count() == 0) {
        p.setPen(palette().color(QPalette::PlaceholderText));
        p.drawText(QRect(0, 24, width(), 24), Qt::AlignHCenter | Qt::AlignTop, tr("This folder is empty."));
    }
    p.setClipRect(QRect(0, 0, static_cast<int>(layout_.view_w), static_cast<int>(layout_.view_h)));
    const auto [first, last] = layout_.visible(offset());
    for (long i = first; i <= last; ++i) {
        paint_item(p, static_cast<int>(i), item_rect(static_cast<int>(i)));
    }
    if (band_active_) {
        const QColor accent = palette().color(QPalette::Highlight);
        QColor fill = accent;
        fill.setAlpha(40);
        p.setPen(QPen(accent, 1, Qt::DotLine));
        p.setBrush(fill);
        p.drawRect(marquee_rect().adjusted(0, 0, -1, -1));
    }
}

void FileGrid::paint_item(QPainter& p, int row, const QRect& cell) {
    const FileEntry& e = model_.entry(row);
    const bool selected = table_.selectionModel()->isRowSelected(row, QModelIndex());
    const bool lead = row == table_.focused_row();
    const QRect r = cell.adjusted(1, 1, -1, -1);
    const QPalette& pal = palette();
    p.save();
    if (selected) {
        p.setPen(Qt::NoPen);
        p.setBrush(pal.color(hasFocus() ? QPalette::Active : QPalette::Inactive, QPalette::Highlight));
        p.drawRoundedRect(r, 4, 4);
    }
    if (row == drop_index_) {
        p.setPen(QPen(pal.color(QPalette::Highlight), 2));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(r, 4, 4);
    } else if (lead && hasFocus()) {
        p.setPen(QPen(pal.color(QPalette::Highlight), 1, selected ? Qt::DotLine : Qt::SolidLine));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(r, 4, 4);
    }
    if (e.is_hidden()) {
        p.setOpacity(0.6);
    }
    const QColor text_color = pal.color(selected ? QPalette::HighlightedText : QPalette::Text);
    const QColor muted = selected ? text_color : pal.color(QPalette::PlaceholderText);
    const int px = icon_px();
    const bool below = view::text_below_icon(mode_);

    QRect icon_box;
    if (below) {
        icon_box = QRect(r.x() + (r.width() - px) / 2, r.y() + kInset, px, px);
    } else {
        icon_box = QRect(r.x() + kInset, r.y() + (r.height() - px) / 2, px, px);
    }
    const QImage* thumb = px >= view::kThumbnailMin ? thumbnails_.find(e, px) : nullptr;
    if (thumb != nullptr) {
        QSize s = thumb->size().scaled(px, px, Qt::KeepAspectRatio);
        const QRect t(icon_box.x() + (px - s.width()) / 2, icon_box.y() + (px - s.height()) / 2, s.width(), s.height());
        p.drawImage(t, *thumb);
    } else {
        // the file type's icon in its colour (cached per type, size and colour: a theme change draws the new one)
        p.drawPixmap(icon_box, mdi::pixmap(e.category(), e.is_directory() && e.is_symlink(), px, devicePixelRatioF()));
    }

    p.setFont(font());
    const QFontMetrics fm(font());
    const QString name = qstr(e.name());
    p.setPen(text_color);
    if (below) {
        const int tw = r.width() - 2 * kInset;
        const QStringList lines = wrapped(name, font(), tw, 2);
        int y = icon_box.bottom() + 1 + kInset;
        for (const QString& line : lines) {
            p.drawText(QRect(r.x() + kInset, y, tw, fm.height()), Qt::AlignHCenter | Qt::AlignTop, line);
            y += fm.height();
        }
        p.restore();
        return;
    }
    const int tx = icon_box.right() + 1 + kGap;
    const int tw = std::max(0, r.right() - kInset - tx);
    const int lh = fm.height();
    const auto line = [&](const QString& text, int y, int width, const QColor& color, int x) {
        p.setPen(color);
        p.drawText(QRect(x, y, width, lh), Qt::AlignLeft | Qt::AlignVCenter,
                   fm.elidedText(text, Qt::ElideRight, width));
    };
    if (mode_ == view::Mode::Tiles) {
        const int top = r.y() + (r.height() - 3 * lh) / 2;
        line(name, top, tw, text_color, tx);
        line(qstr(e.type()), top + lh, tw, muted, tx);
        line(e.is_directory() ? QString() : qstr(formats::size(e.size())), top + 2 * lh, tw, muted, tx);
    } else if (mode_ == view::Mode::Content) {
        const int right_w = static_cast<int>(std::min(240.0, tw * 0.45));
        const int lw = tw - right_w - kGap;
        const int top = r.y() + (r.height() - 2 * lh) / 2;
        line(name, top, lw, text_color, tx);
        line(qstr(e.type()), top + lh, lw, muted, tx);
        const int rx = tx + lw + kGap;
        line(e.modified() ? qstr("Date modified: " + formats::date(e.modified())) : QString(), top, right_w, muted, rx);
        line(e.is_directory() ? QString() : qstr("Size: " + formats::size(e.size())), top + lh, right_w, muted, rx);
    } else {
        line(name, r.y() + (r.height() - lh) / 2, tw, text_color, tx);
    }
    p.restore();
}

QRect FileGrid::marquee_rect() const {
    if (!band_active_) {
        return {};
    }
    const double off_x = columns() ? offset() : 0;
    const double off_y = columns() ? 0 : offset();
    const auto clamp = [](double v, double lo, double hi) { return std::max(lo, std::min(hi, v)); };
    const double x1 = clamp(band_anchor_.x() - off_x, 0, layout_.view_w);
    const double y1 = clamp(band_anchor_.y() - off_y, 0, layout_.view_h);
    const double x2 = clamp(mouse_pos_.x(), 0, layout_.view_w);
    const double y2 = clamp(mouse_pos_.y(), 0, layout_.view_h);
    return QRect(QPoint(static_cast<int>(std::min(x1, x2)), static_cast<int>(std::min(y1, y2))),
                 QPoint(static_cast<int>(std::max(x1, x2)), static_cast<int>(std::max(y1, y2))));
}

// ---- events ----

void FileGrid::resizeEvent(QResizeEvent*) {
    relayout();
}

void FileGrid::showEvent(QShowEvent*) {
    relayout();
}

void FileGrid::hideEvent(QHideEvent*) {
    thumbnails_.forget(this);  // the queued decodes are not wanted any more
}

void FileGrid::changeEvent(QEvent* event) {
    QWidget::changeEvent(event);
    if (event->type() == QEvent::FontChange || event->type() == QEvent::StyleChange ||
        event->type() == QEvent::PaletteChange) {
        list_col_ = -1;
        relayout();
        update();
    }
}

void FileGrid::focusInEvent(QFocusEvent*) {
    update();
}

void FileGrid::focusOutEvent(QFocusEvent*) {
    update();
}

void FileGrid::wheelEvent(QWheelEvent* event) {
    if (event->modifiers() & Qt::ControlModifier) {
        event->ignore();  // Ctrl+wheel changes the view mode (FileTab)
        return;
    }
    const QPoint pixels = event->pixelDelta();
    const QPoint angle = event->angleDelta();
    // a notch (120) scrolls 40 px, like a JavaFX wheel; a touchpad gives pixels; List scrolls sideways
    int delta;
    if (!pixels.isNull()) {
        delta = columns() && pixels.x() == 0 ? pixels.y() : columns() ? pixels.x() : pixels.y();
    } else {
        delta = (columns() && angle.x() == 0 ? angle.y() : columns() ? angle.x() : angle.y()) / 3;
    }
    bar_->setValue(bar_->value() - delta);
    event->accept();
}

void FileGrid::select(int row, bool range, bool toggle) {
    if (row < 0 || row >= count()) {
        return;
    }
    if (range) {
        const int from = anchor_ >= 0 && anchor_ < count() ? anchor_ : std::max(0, table_.focused_row());
        table_.select_range(from, row, toggle);
        return;
    }
    if (toggle) {
        table_.toggle_row(row);
    } else {
        table_.select_only(row);
    }
    anchor_ = row;
}

void FileGrid::mousePressEvent(QMouseEvent* event) {
    setFocus(Qt::MouseFocusReason);
    const QPoint pos = event->position().toPoint();
    if (event->button() == Qt::RightButton) {
        right_press(pos);
        event->accept();
        return;
    }
    if (event->button() != Qt::LeftButton) {
        return;
    }
    table_.stop_marking();
    table_.stop_typing();
    pressed_ = index_at(pos);
    deferred_select_ = false;
    drag_started_ = false;
    drag_armed_ = false;
    band_armed_ = false;
    press_pos_ = pos;
    mouse_pos_ = pos;
    const bool shortcut = event->modifiers() & Qt::ControlModifier;
    const bool shift = event->modifiers() & Qt::ShiftModifier;
    if (pressed_ >= 0) {
        drag_armed_ = true;
        if (!shortcut && !shift && table_.selectionModel()->isRowSelected(pressed_, QModelIndex())) {
            // keep a multi-selection for dragging; a plain click selects just this one on release
            deferred_select_ = true;
            table_.focus_row(pressed_);
        } else {
            select(pressed_, shift, shortcut);
        }
    } else {
        band_armed_ = true;
        band_toggle_ = shortcut;
        band_anchor_ = to_content(pos);
        band_base_paths_.clear();
        if (shortcut || shift) {
            band_base_paths_ = table_.selected_row_paths();
        }
        band_base_ = table_.rows_showing(band_base_paths_);
        band_hits_valid_ = false;
    }
    event->accept();
}

QPointF FileGrid::to_content(const QPoint& pos) const {
    return QPointF(pos.x() + (columns() ? offset() : 0), pos.y() + (columns() ? 0 : offset()));
}

void FileGrid::mouseMoveEvent(QMouseEvent* event) {
    if (!(event->buttons() & Qt::LeftButton)) {
        return;
    }
    const QPoint pos = event->position().toPoint();
    if (band_armed_) {
        band_move(pos);
        event->accept();
        return;
    }
    if (drag_armed_ && (pos - press_pos_).manhattanLength() >= QApplication::startDragDistance()) {
        drag_armed_ = false;
        begin_drag();
        event->accept();
    }
}

void FileGrid::mouseReleaseEvent(QMouseEvent* event) {
    if (event->button() != Qt::LeftButton) {
        return;
    }
    if (band_active_) {
        band_end();
    } else if (band_armed_ && !(event->modifiers() & (Qt::ControlModifier | Qt::ShiftModifier))) {
        table_.selectionModel()->clearSelection();  // a click on empty space
    } else if (deferred_select_ && !drag_started_ && pressed_ >= 0) {
        select(pressed_, false, false);
    }
    band_armed_ = false;
    drag_armed_ = false;
    deferred_select_ = false;
    event->accept();
}

void FileGrid::mouseDoubleClickEvent(QMouseEvent* event) {
    const int item = index_at(event->position().toPoint());
    if (event->button() == Qt::LeftButton && item >= 0) {
        if (!table_.selectionModel()->isRowSelected(item, QModelIndex())) {
            select(item, false, false);  // the press of this click did not get here
        }
        emit open_requested();
        event->accept();
        return;
    }
    mousePressEvent(event);
}

void FileGrid::right_press(const QPoint& pos) {
    setFocus(Qt::MouseFocusReason);
    table_.stop_typing();
    const int i = index_at(pos);
    if (i < 0) {
        table_.selectionModel()->clearSelection();  // the menu of the empty space is the folder's
        return;
    }
    if (!table_.selectionModel()->isRowSelected(i, QModelIndex())) {
        select(i, false, false);
    }
}

// ---- the selection box ----

void FileGrid::band_move(const QPoint& pos) {
    mouse_pos_ = pos;
    if (!band_active_) {
        if (std::abs(pos.x() - press_pos_.x()) < kDragThreshold && std::abs(pos.y() - press_pos_.y()) < kDragThreshold) {
            return;
        }
        band_active_ = true;
        autoscroll_.start();
    }
    band_update();
}

void FileGrid::band_update() {
    const QPointF mouse = to_content(mouse_pos_);
    const std::vector<std::size_t> hits = layout_.box_hits({band_anchor_.x(), band_anchor_.y()}, {mouse.x(), mouse.y()});
    update();
    if (band_hits_valid_ && hits == band_hits_) {
        return;
    }
    band_hits_ = hits;
    band_hits_valid_ = true;
    std::vector<bool> selection = band_base_;
    selection.resize(static_cast<std::size_t>(count()), false);
    for (const std::size_t h : hits) {
        if (h < selection.size()) {
            selection[h] = band_toggle_ ? !band_base_[h] : true;
        }
    }
    table_.select_rows(selection);
}

void FileGrid::band_step() {
    if (!band_active_) {
        return;
    }
    const double pos = columns() ? mouse_pos_.x() : mouse_pos_.y();
    const double step = marquee::scroll_step(pos, 0, layout_.view_along());
    if (step != 0) {
        bar_->setValue(bar_->value() + static_cast<int>(step < 0 ? std::floor(step) : std::ceil(step)));
        band_update();
    }
}

void FileGrid::band_end() {
    autoscroll_.stop();
    band_active_ = false;
    update();
}

// ---- keys ----

void FileGrid::keyPressEvent(QKeyEvent* event) {
    if (mac_keys::is_explorer_ctrl(*event)) {
        // the Mac's physical Ctrl key: Explorer's Ctrl+arrows and Ctrl+Space (Cmd+arrows are Finder's)
        QKeyEvent ctrl(event->type(), event->key(), mac_keys::as_explorer(event->modifiers()), event->text(),
                       event->isAutoRepeat(), static_cast<ushort>(event->count()));
        keyPressEvent(&ctrl);
        event->setAccepted(ctrl.isAccepted());
        return;
    }
    const auto mods = event->modifiers();
    const int key = event->key();
    const QString typed = event->text();
    if (key == Qt::Key_Menu || (key == Qt::Key_F10 && (mods & Qt::ShiftModifier))) {
        open_context_menu(std::nullopt);
        event->accept();
        return;
    }
    if (count() == 0) {
        QWidget::keyPressEvent(event);
        return;
    }
    if (key == Qt::Key_Space && (mods & Qt::ControlModifier) && !(mods & Qt::AltModifier)) {
        table_.toggle_row(table_.focused_row());  // Ctrl+Space toggles the focused item, as Ctrl+click does
        event->accept();
        return;
    }
    if (key == Qt::Key_Space && !(mods & (Qt::ControlModifier | Qt::AltModifier))) {
        if (table_.typing_ahead()) {
            table_.type_character(typed);  // a space within a typed name
            ensure_visible(table_.focused_row());
        } else {
            table_.toggle_focused();
        }
        event->accept();
        return;
    }
    if (!typed.isEmpty() && typed.at(0).isPrint() && !(mods & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier))) {
        table_.type_character(typed);
        ensure_visible(table_.focused_row());
        event->accept();
        return;
    }
    grid::Move move;
    switch (key) {
        case Qt::Key_Left: move = grid::Move::Left; break;
        case Qt::Key_Right: move = grid::Move::Right; break;
        case Qt::Key_Up: move = grid::Move::Up; break;
        case Qt::Key_Down: move = grid::Move::Down; break;
        case Qt::Key_Home: move = grid::Move::Home; break;
        case Qt::Key_End: move = grid::Move::End; break;
        case Qt::Key_PageUp: move = grid::Move::PageUp; break;
        case Qt::Key_PageDown: move = grid::Move::PageDown; break;
        default:
            QWidget::keyPressEvent(event);
            return;
    }
    if (mods & Qt::AltModifier) {
        QWidget::keyPressEvent(event);  // Alt+arrows are history navigation
        return;
    }
    const int cur = table_.focused_row();
    const int target = static_cast<int>(layout_.target(move, cur));
    const bool shift = mods & Qt::ShiftModifier;
    if (shift) {
        table_.stop_marking();
    }
    // while items are marked with Space, plain arrows only move the focus too
    if (((mods & Qt::ControlModifier) || table_.is_marking()) && !shift) {
        table_.focus_row(target);
    } else {
        select(target, shift, false);
    }
    ensure_visible(target);
    event->accept();
}

// ---- menus ----

QPoint FileGrid::focused_item_point() const {
    const int row = table_.focused_row();
    if (row < 0 || row >= count()) {
        return QPoint(20, 10);
    }
    const QRect r = item_rect(row);
    return QPoint(std::max(0, std::min(width() - 1, r.center().x())), std::max(0, std::min(height() - 1, r.center().y())));
}

void FileGrid::open_context_menu(std::optional<QPoint> pos) {
    if (!menu_provider_) {
        return;
    }
    if (context_menu_ != nullptr) {
        context_menu_->close();
    }
    QMenu* menu = menu_provider_();  // built now, filled before it is shown
    if (menu == nullptr) {
        return;
    }
    context_menu_ = menu;
    menu->popup(mapToGlobal(pos ? *pos : focused_item_point()));
}

void FileGrid::contextMenuEvent(QContextMenuEvent* event) {
    if (event->reason() == QContextMenuEvent::Keyboard) {
        open_context_menu(std::nullopt);
    } else {
        open_context_menu(mapFromGlobal(event->globalPos()));
    }
    event->accept();
}

// ---- drag and drop ----

void FileGrid::set_drop_handling(std::function<std::filesystem::path()> folder, DropSink sink) {
    drop_folder_ = std::move(folder);
    drop_sink_ = std::move(sink);
}

void FileGrid::set_drop_index(int row) {
    if (row != drop_index_) {
        drop_index_ = row;
        update();
    }
}

void FileGrid::begin_drag() {
    drag_started_ = true;
    deferred_select_ = false;
    std::vector<drag::Item> items;  // from the listing: the drag never asks the file system
    for (const FileEntry& e : table_.selected_entries()) {
        items.push_back({e.path(), e.is_directory()});
    }
    QPointer<FileGrid> self(this);
    drag::start(this, items);
    if (self) {
        set_drop_index(-1);
    }
}

int FileGrid::folder_at(const QPoint& pos) const {
    const int i = index_at(pos);
    return i >= 0 && model_.entry(i).is_directory() ? i : -1;
}

void FileGrid::dragEnterEvent(QDragEnterEvent* event) {
    dragMoveEvent(event);
}

void FileGrid::dragMoveEvent(QDragMoveEvent* event) {
    const int folder = folder_at(event->position().toPoint());
    // over a folder item the drop goes into it; elsewhere (files, empty space) into the tab's folder
    if (folder >= 0 && drag::accept(event, model_.entry(folder).path())) {
        set_drop_index(folder);
        return;
    }
    set_drop_index(-1);
    if (!drop_folder_ || !drag::accept(event, drop_folder_())) {
        event->ignore();
    }
}

void FileGrid::dragLeaveEvent(QDragLeaveEvent* event) {
    set_drop_index(-1);
    event->accept();
}

void FileGrid::dropEvent(QDropEvent* event) {
    set_drop_index(-1);
    if (!drop_sink_) {
        event->ignore();
        return;
    }
    const int folder = folder_at(event->position().toPoint());
    std::filesystem::path target;
    if (folder >= 0 && drag::can_drop(event->mimeData(), model_.entry(folder).path())) {
        target = model_.entry(folder).path();
    } else if (drop_folder_ && drag::can_drop(event->mimeData(), drop_folder_())) {
        target = drop_folder_();
    }
    if (target.empty() || !drag::accept(event, target)) {
        event->ignore();
        return;
    }
    drop_sink_(drag::files(event->mimeData()), target);  // asks Move or Copy later, never inside this event
}

}  // namespace fileem::ui
