#include "ui/file_table.h"

#include <QAction>
#include <QHeaderView>
#include <QItemSelection>
#include <QKeyEvent>
#include <QContextMenuEvent>
#include <QApplication>
#include <QMouseEvent>
#include <QPainter>
#include <QScrollBar>
#include <algorithm>
#include <unordered_set>

#include "core/text.h"
#include "ui/dnd.h"
#include "ui/qt_text.h"
#include "ui/mac_keys.h"

namespace fileem::ui {

using columns::Column;

namespace {

struct PathHash {
    std::size_t operator()(const std::filesystem::path& p) const { return std::filesystem::hash_value(p); }
};

}  // namespace

FileTable::FileTable(FileListModel& model, Session& session, QWidget* parent)
    : QTableView(parent), model_(model), session_(session) {
    setObjectName(QStringLiteral("file-table"));
    setModel(&model_);
    setSelectionBehavior(QAbstractItemView::SelectRows);
    setSelectionMode(QAbstractItemView::ExtendedSelection);
    setShowGrid(false);
    setTabKeyNavigation(false);
    setEditTriggers(QAbstractItemView::NoEditTriggers);
    setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
    setWordWrap(false);
    setTextElideMode(Qt::ElideMiddle);
    verticalHeader()->hide();
    verticalHeader()->setSectionResizeMode(QHeaderView::Fixed);
    verticalHeader()->setDefaultSectionSize(24);
    QHeaderView* h = horizontalHeader();
    h->setSectionsMovable(true);
    h->setSectionsClickable(true);
    h->setSortIndicatorShown(true);
    h->setStretchLastSection(false);
    h->setHighlightSections(false);
    h->setSectionResizeMode(QHeaderView::Interactive);
    h->setContextMenuPolicy(Qt::CustomContextMenu);

    layout_ = columns::Layout::restore(session_);
    sort_ = columns::Sort::restore(session_);
    apply_layout();
    apply_sort();

    connect(h, &QHeaderView::sectionResized, this, [this](int logical, int, int size) {
        if (applying_ || size <= 0 || horizontalHeader()->isSectionHidden(logical)) {
            return;
        }
        layout_.width[static_cast<std::size_t>(logical)] = size;
        save_layout();
    });
    connect(h, &QHeaderView::sectionMoved, this, [this] { column_moved(); });
    connect(h, &QHeaderView::sectionClicked, this, [this](int logical) { header_clicked(columns::kAll[logical]); });
    connect(h, &QHeaderView::customContextMenuRequested, this, [this](const QPoint& pos) {
        QMenu* m = column_menu();
        m->popup(horizontalHeader()->mapToGlobal(pos));
    });
    connect(this, &QTableView::doubleClicked, this, [this] { emit open_requested(); });

    setAcceptDrops(true);  // the drops are handled here (drop_target); the view's own drag support stays off
    setDragEnabled(false);
    autoscroll_.setInterval(16);
    connect(&autoscroll_, &QTimer::timeout, this, [this] { marquee_scroll(); });
    // A refresh during a box selection: the rows it started from are found again by path, and the
    // box selects again from the new rows (row numbers from before the refresh mean other files now).
    connect(&model_, &QAbstractItemModel::modelReset, this, [this] {
        if (marquee_armed_) {
            marquee_base_ = rows_showing(marquee_base_paths_);
            marquee_rows_ = {-1, -2};
        }
    });
}

std::vector<bool> FileTable::rows_showing(const std::vector<std::filesystem::path>& paths) const {
    std::vector<bool> rows(static_cast<std::size_t>(model_.rowCount()), false);
    if (paths.empty()) {
        return rows;
    }
    const std::set<std::filesystem::path> wanted(paths.begin(), paths.end());
    for (int r = 0; r < model_.rowCount(); ++r) {
        if (wanted.count(model_.entry(r).path()) != 0) {
            rows[static_cast<std::size_t>(r)] = true;
        }
    }
    return rows;
}

std::vector<std::filesystem::path> FileTable::selected_row_paths() const {
    std::vector<std::filesystem::path> out;
    for (const QModelIndex& i : selectionModel()->selectedRows()) {
        out.push_back(model_.entry(i.row()).path());
    }
    return out;
}

// ---- columns ----

void FileTable::apply_layout() {
    applying_ = true;
    QHeaderView* h = horizontalHeader();
    for (int visual = 0; visual < columns::kCount; ++visual) {
        const int logical = columns::index(layout_.order[static_cast<std::size_t>(visual)]);
        h->moveSection(h->visualIndex(logical), visual);
    }
    for (Column c : columns::kAll) {
        const int logical = columns::index(c);
        const auto i = static_cast<std::size_t>(logical);
        h->setSectionHidden(logical, !layout_.visible[i]);
        h->resizeSection(logical, layout_.width[i]);
    }
    applying_ = false;
    fit_columns();
}

void FileTable::fit_columns() {
    const QHeaderView* h = horizontalHeader();
    std::vector<int> logicals;
    std::vector<int> preferred;
    int name_at = -1;
    for (int visual = 0; visual < columns::kCount; ++visual) {
        const int logical = h->logicalIndex(visual);
        if (h->isSectionHidden(logical)) {
            continue;
        }
        if (logical == columns::index(Column::Name)) {
            name_at = static_cast<int>(logicals.size());
        }
        logicals.push_back(logical);
        preferred.push_back(layout_.width[static_cast<std::size_t>(logical)]);
    }
    fitted_width_ = viewport()->width();
    const std::vector<int> widths = columns::fit(preferred, name_at, fitted_width_);
    const bool was_applying = applying_;
    applying_ = true;  // fitted widths are never saved
    for (std::size_t i = 0; i < logicals.size(); ++i) {
        if (columnWidth(logicals[i]) != widths[i]) {
            horizontalHeader()->resizeSection(logicals[i], widths[i]);
        }
    }
    applying_ = was_applying;
}

bool FileTable::viewportEvent(QEvent* event) {
    // Only a new width: the horizontal scroll bar a dragged column brings only makes the list lower, and must not
    // fit that column back. A new width also comes when only the vertical scroll bar came or went.
    if (event->type() == QEvent::Resize && viewport()->width() != fitted_width_) {
        fit_columns();
    }
    return QTableView::viewportEvent(event);
}

void FileTable::save_layout() {
    layout_.save(session_);
    emit layout_changed();
}

void FileTable::column_moved() {
    if (applying_) {
        return;
    }
    QHeaderView* h = horizontalHeader();
    layout_.order.clear();
    for (int visual = 0; visual < columns::kCount; ++visual) {
        layout_.order.push_back(columns::kAll[h->logicalIndex(visual)]);
    }
    save_layout();
}

void FileTable::set_column_visible(Column column, bool visible) {
    const int logical = columns::index(column);
    layout_.visible[static_cast<std::size_t>(logical)] = visible;
    if (layout_.shown().empty()) {
        layout_.visible[0] = true;  // a list without any column shows nothing
    }
    applying_ = true;
    horizontalHeader()->setSectionHidden(logical, !layout_.visible[static_cast<std::size_t>(logical)]);
    if (visible) {
        horizontalHeader()->resizeSection(logical, layout_.width[static_cast<std::size_t>(logical)]);
    }
    applying_ = false;
    save_layout();
    fit_columns();
}

void FileTable::set_column_width(Column column, int width) {
    // Saved here: a column fitted to that width already sends no sectionResized.
    layout_.width[static_cast<std::size_t>(columns::index(column))] = std::max(20, width);
    save_layout();
    applying_ = true;
    horizontalHeader()->resizeSection(columns::index(column), std::max(20, width));
    applying_ = false;
    fit_columns();
}

void FileTable::move_column_before(Column column, Column before) {
    QHeaderView* h = horizontalHeader();
    h->moveSection(h->visualIndex(columns::index(column)), h->visualIndex(columns::index(before)));
}

std::vector<Column> FileTable::shown_columns() const {
    std::vector<Column> out;
    const QHeaderView* h = horizontalHeader();
    for (int visual = 0; visual < columns::kCount; ++visual) {
        const int logical = h->logicalIndex(visual);
        if (!h->isSectionHidden(logical)) {
            out.push_back(columns::kAll[logical]);
        }
    }
    return out;
}

QPoint FileTable::header_point(Column column) const {
    const QHeaderView* h = horizontalHeader();
    const int logical = columns::index(column);
    return {h->sectionViewportPosition(logical) + h->sectionSize(logical) / 2, h->height() / 2};
}

QMenu* FileTable::column_menu() {
    if (menu_ != nullptr) {
        menu_->close();
        menu_->deleteLater();
    }
    auto* menu = new QMenu(this);
    for (Column c : columns::kAll) {
        QAction* a = menu->addAction(QString::fromLatin1(columns::info(c).title));
        a->setCheckable(true);
        a->setChecked(layout_.visible[static_cast<std::size_t>(columns::index(c))]);
        a->setEnabled(c != Column::Name);  // the name column always stays
        connect(a, &QAction::toggled, this, [this, c](bool on) { set_column_visible(c, on); });
    }
    menu_ = menu;
    return menu;
}

// ---- sort ----

void FileTable::apply_sort() {
    applying_ = true;
    QHeaderView* h = horizontalHeader();
    if (sort_.column) {
        h->setSortIndicator(columns::index(*sort_.column), sort_.ascending ? Qt::AscendingOrder : Qt::DescendingOrder);
        h->setSortIndicatorShown(true);
    } else {
        h->setSortIndicatorShown(false);
    }
    applying_ = false;
}

void FileTable::sort_by(Column column, bool ascending) {
    if (!columns::info(column).sort) {
        return;
    }
    sort_.column = column;
    sort_.ascending = ascending;
    if (!layout_.visible[static_cast<std::size_t>(columns::index(column))]) {
        set_column_visible(column, true);
    }
    apply_sort();
    sort_.save(session_);
    emit sort_changed();
}

void FileTable::header_clicked(Column column) {
    if (!columns::info(column).sort) {
        return;
    }
    const bool same = sort_.column && *sort_.column == column;
    sort_by(column, same ? !sort_.ascending : true);
}

// ---- rows ----

int FileTable::focused_row() const {
    const QModelIndex i = currentIndex();
    return i.isValid() ? i.row() : -1;
}

void FileTable::focus_row(int row) {
    if (row >= 0 && row < model_.rowCount()) {
        selectionModel()->setCurrentIndex(model_.index(row, 0), QItemSelectionModel::NoUpdate);
    }
}

void FileTable::select_only(int row) {
    if (row >= 0 && row < model_.rowCount()) {
        anchor_ = model_.index(row, 0);
        selectionModel()->setCurrentIndex(model_.index(row, 0),
                                          QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
    }
}

void FileTable::select_range(int from, int to, bool keep) {
    const int count = model_.rowCount();
    if (count <= 0) {
        return;
    }
    from = std::max(0, std::min(count - 1, from));
    to = std::max(0, std::min(count - 1, to));
    selectionModel()->select(QItemSelection(model_.index(std::min(from, to), 0),
                                            model_.index(std::max(from, to), columns::kCount - 1)),
                             keep ? QItemSelectionModel::Select : QItemSelectionModel::ClearAndSelect);
    focus_row(to);
}

void FileTable::toggle_row(int row) {
    if (row < 0 || row >= model_.rowCount()) {
        return;
    }
    selectionModel()->select(QItemSelection(model_.index(row, 0), model_.index(row, columns::kCount - 1)),
                             QItemSelectionModel::Toggle);
    focus_row(row);
    anchor_ = model_.index(row, 0);
}

void FileTable::toggle_focused() {
    type_ahead_.reset();  // the next letter starts a new name
    const int row = focused_row();
    if (row < 0) {
        return;
    }
    toggle_row(row);
    marking_ = true;
}

void FileTable::ensure_visible(int row) {
    if (row >= 0 && row < model_.rowCount()) {
        scrollTo(model_.index(row, 0), QAbstractItemView::EnsureVisible);
    }
}

int FileTable::visible_rows() const {
    return std::max(1, viewport()->height() / std::max(1, verticalHeader()->defaultSectionSize()));
}

std::vector<std::filesystem::path> FileTable::selected_paths() const {
    std::vector<std::filesystem::path> out;
    for (const QModelIndex& i : selectionModel()->selectedRows()) {
        out.push_back(model_.entry(i.row()).path());
    }
    return out;
}

std::vector<FileEntry> FileTable::selected_entries() const {
    std::vector<FileEntry> out;
    QModelIndexList rows = selectionModel()->selectedRows();
    std::sort(rows.begin(), rows.end(), [](const QModelIndex& a, const QModelIndex& b) { return a.row() < b.row(); });
    for (const QModelIndex& i : rows) {
        out.push_back(model_.entry(i.row()));
    }
    return out;
}

void FileTable::restore_selection(const std::vector<std::filesystem::path>& paths, bool scroll) {
    const std::unordered_set<std::filesystem::path, PathHash> wanted(paths.begin(), paths.end());
    QItemSelection selection;
    int first = -1;
    int run_start = -1;
    const int rows = model_.rowCount();
    const auto flush = [&](int end) {
        if (run_start >= 0) {
            selection.select(model_.index(run_start, 0), model_.index(end, columns::kCount - 1));
            run_start = -1;
        }
    };
    for (int r = 0; r < rows && !wanted.empty(); ++r) {
        if (wanted.count(model_.entry(r).path()) != 0) {
            first = first < 0 ? r : first;
            run_start = run_start < 0 ? r : run_start;
        } else {
            flush(r - 1);
        }
    }
    flush(rows - 1);
    selectionModel()->clearSelection();
    if (!selection.isEmpty()) {
        // one selection change, not one per item: every change re-runs the selection listeners
        selectionModel()->select(selection, QItemSelectionModel::ClearAndSelect);
    }
    if (first >= 0) {
        focus_row(first);
        anchor_ = model_.index(first, 0);
        if (scroll) {
            ensure_visible(first);
        }
    }
}

void FileTable::keep_selection(const std::function<void()>& change) {
    const std::vector<std::filesystem::path> selected = selected_paths();
    const int focus = focused_row();
    std::filesystem::path focused;
    if (focus >= 0) {
        focused = model_.entry(focus).path();
    }
    change();
    restore_selection(selected, false);
    if (!focused.empty()) {
        const int row = model_.row_of(focused);
        if (row >= 0) {
            focus_row(row);
        }
    }
}

// ---- type-ahead ----

bool FileTable::typing_ahead() const {
    if (!type_ahead_.active(TypeAhead::Clock::now())) {
        return false;
    }
    const std::string prefix = text::to_lower(type_ahead_.prefix()) + " ";
    for (int r = 0; r < model_.rowCount(); ++r) {
        if (text::to_lower(model_.entry(r).name()).rfind(prefix, 0) == 0) {
            return true;
        }
    }
    return false;
}

void FileTable::type_character(const QString& typed) {
    const std::string prefix = type_ahead_.type(utf8(typed), TypeAhead::Clock::now());
    if (prefix.empty()) {
        return;
    }
    const std::string wanted = text::to_lower(prefix);
    for (int r = 0; r < model_.rowCount(); ++r) {
        if (text::to_lower(model_.entry(r).name()).rfind(wanted, 0) == 0) {
            if (is_marking()) {
                focus_row(r);  // while items are marked a typed name only moves the focus
            } else {
                select_only(r);
            }
            ensure_visible(r);
            break;
        }
    }
}

void FileTable::keyPressEvent(QKeyEvent* event) {
    if (mac_keys::is_explorer_ctrl(*event)) {
        // the Mac's physical Ctrl key: Explorer's Ctrl+arrows and Ctrl+Space (Cmd+arrows are Finder's)
        QKeyEvent ctrl(event->type(), event->key(), mac_keys::as_explorer(event->modifiers()), event->text(),
                       event->isAutoRepeat(), static_cast<ushort>(event->count()));
        keyPressEvent(&ctrl);
        event->setAccepted(ctrl.isAccepted());
        return;
    }
    const QString typed = event->text();
    const auto mods = event->modifiers();
    if (event->key() == Qt::Key_Menu || (event->key() == Qt::Key_F10 && (mods & Qt::ShiftModifier))) {
        open_context_menu(std::nullopt);  // at the focused row
        event->accept();
        return;
    }
    if (!typed.isEmpty() && typed.at(0).isPrint() &&
        !(mods & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier))) {
        type_character(typed);
        event->accept();
        return;
    }
    const int key = event->key();
    const int rows = model_.rowCount();
    const bool movement = key == Qt::Key_Up || key == Qt::Key_Down || key == Qt::Key_PageUp ||
                          key == Qt::Key_PageDown || key == Qt::Key_Home || key == Qt::Key_End;
    if (movement && !(mods & (Qt::ControlModifier | Qt::AltModifier)) && is_marking() && rows > 0) {
        if (mods & Qt::ShiftModifier) {
            marking_ = false;  // a range ends the marking; the arrows below select it as usual
        } else {
            // plain arrows only move the focus (like Ctrl+arrows), so the marks stay
            const int cur = std::max(0, focused_row());
            const int page = std::max(1, visible_rows() - 1);
            const int target = key == Qt::Key_Up         ? cur - 1
                               : key == Qt::Key_Down     ? cur + 1
                               : key == Qt::Key_PageUp   ? cur - page
                               : key == Qt::Key_PageDown ? cur + page
                               : key == Qt::Key_Home     ? 0
                                                         : rows - 1;
            const int to = std::max(0, std::min(rows - 1, target));
            focus_row(to);
            ensure_visible(to);
            event->accept();
            return;
        }
    }
    if ((key == Qt::Key_Home || key == Qt::Key_End) && !(mods & Qt::ControlModifier) && rows > 0) {
        // Qt's Home / End go to the first / last column; here they go to the first / last row
        const int target = key == Qt::Key_Home ? 0 : rows - 1;
        const QModelIndex to = model_.index(target, 0);
        if (mods & Qt::ShiftModifier) {
            const int from = anchor_.isValid() ? anchor_.row() : std::max(0, focused_row());
            selectionModel()->select(QItemSelection(model_.index(std::min(from, target), 0),
                                                    model_.index(std::max(from, target), columns::kCount - 1)),
                                     QItemSelectionModel::ClearAndSelect);
            selectionModel()->setCurrentIndex(to, QItemSelectionModel::NoUpdate);
        } else {
            select_only(target);
            anchor_ = to;
        }
        ensure_visible(target);
        event->accept();
        return;
    }
    QTableView::keyPressEvent(event);
    const bool moves = key == Qt::Key_Up || key == Qt::Key_Down || key == Qt::Key_PageUp || key == Qt::Key_PageDown;
    if (moves && !(mods & Qt::ShiftModifier) && currentIndex().isValid()) {
        anchor_ = model_.index(currentIndex().row(), 0);
    }
}

void FileTable::mousePressEvent(QMouseEvent* event) {
    drag_armed_ = false;
    marquee_armed_ = false;
    if (event->button() == Qt::RightButton) {
        right_press(event->position().toPoint());
        event->accept();
        return;
    }
    const QPoint pos = event->position().toPoint();
    const QModelIndex hit = indexAt(pos);
    if (event->button() == Qt::LeftButton) {
        marking_ = false;  // a click makes the selection another way: arrows select again
        press_pos_ = pos;
        mouse_pos_ = pos;
        const bool on_name =
            hit.isValid() && hit.column() == name_column() && pos.x() <= name_content_right(hit.row()) + 4;
        const bool on_selected = hit.isValid() && !(event->modifiers() & (Qt::ControlModifier | Qt::ShiftModifier)) &&
                                 selectionModel()->isRowSelected(hit.row(), QModelIndex());
        if (on_name || on_selected) {
            drag_armed_ = true;  // a press on a row's icon or name, or anywhere on a selected row, drags the files
        } else {
            // anywhere else (empty space, other columns of rows not selected) starts the box
            marquee_armed_ = true;
            marquee_toggle_ = event->modifiers() & Qt::ControlModifier;
            const bool add = (event->modifiers() & Qt::ShiftModifier) && !marquee_toggle_;
            marquee_base_paths_.clear();
            if (marquee_toggle_ || add) {
                marquee_base_paths_ = selected_row_paths();
            }
            marquee_base_ = rows_showing(marquee_base_paths_);
            anchor_content_y_ = pos.y() + verticalScrollBar()->value();
            marquee_rows_ = {-1, -2};
        }
    }
    if (!hit.isValid() && marquee_armed_) {
        // a press on empty space clears the selection (the box then rebuilds it from what Shift / Ctrl kept)
        setFocus(Qt::MouseFocusReason);
        selectionModel()->clearSelection();
        anchor_ = QModelIndex();
        event->accept();
        return;
    }
    QTableView::mousePressEvent(event);
    if (!(event->modifiers() & Qt::ShiftModifier)) {
        anchor_ = hit.isValid() ? model_.index(hit.row(), 0) : QModelIndex();
    }
}

void FileTable::mouseMoveEvent(QMouseEvent* event) {
    if (event->buttons() & Qt::LeftButton) {
        const QPoint pos = event->position().toPoint();
        if (drag_armed_) {
            if ((pos - press_pos_).manhattanLength() >= QApplication::startDragDistance()) {
                drag_armed_ = false;
                begin_drag();
            }
            event->accept();
            return;
        }
        if (marquee_armed_) {
            marquee_move(pos);  // a box, not a drag-extended selection
            event->accept();
            return;
        }
    }
    QTableView::mouseMoveEvent(event);
}

void FileTable::mouseReleaseEvent(QMouseEvent* event) {
    const bool was_box = marquee_active_;
    drag_armed_ = false;
    marquee_armed_ = false;
    if (was_box) {
        marquee_end();
        setState(NoState);  // the view's own release would reselect the pressed row
        event->accept();
        return;
    }
    QTableView::mouseReleaseEvent(event);
}

void FileTable::right_press(const QPoint& pos) {
    setFocus(Qt::MouseFocusReason);
    type_ahead_.reset();
    const QModelIndex i = indexAt(pos);
    if (!i.isValid()) {
        selectionModel()->clearSelection();  // the menu of the empty space is the folder's
        return;
    }
    if (!selectionModel()->isRowSelected(i.row(), QModelIndex())) {
        select_only(i.row());
    }
}

QPoint FileTable::focused_row_point() const {
    const int row = focused_row();
    if (row < 0) {
        return QPoint(20, 10);
    }
    const QRect r = visualRect(model_.index(row, 0));
    return QPoint(std::min(viewport()->width() - 1, r.left() + 24), r.center().y());
}

void FileTable::open_context_menu(std::optional<QPoint> pos) {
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
    menu->popup(viewport()->mapToGlobal(pos ? *pos : focused_row_point()));
}

void FileTable::contextMenuEvent(QContextMenuEvent* event) {
    if (event->reason() == QContextMenuEvent::Keyboard) {
        open_context_menu(std::nullopt);
    } else {
        open_context_menu(viewport()->mapFromGlobal(event->globalPos()));
    }
    event->accept();
}

// ---- drag and drop ----

int FileTable::name_column() const {
    return columns::index(Column::Name);
}

int FileTable::name_content_right(int row) const {
    const QRect r = visualRect(model_.index(row, name_column()));
    const QFontMetrics fm(font());
    const QString name = qstr(model_.entry(row).name());
    return std::min(r.right(), r.left() + 3 + iconSize().width() + 4 + fm.horizontalAdvance(name));
}

QPoint FileTable::name_point(int row) const {
    const QRect r = visualRect(model_.index(row, name_column()));
    const int right = name_content_right(row);
    return QPoint(std::max(r.left() + 6, (r.left() + right) / 2), r.center().y());
}

QPoint FileTable::cell_point(int row, Column column) const {
    return visualRect(model_.index(row, columns::index(column))).center();
}

void FileTable::set_drop_handling(std::function<std::filesystem::path()> folder, DropSink sink) {
    drop_folder_ = std::move(folder);
    drop_sink_ = std::move(sink);
}

void FileTable::set_drop_row(int row) {
    if (row != drop_row_) {
        drop_row_ = row;
        viewport()->update();
    }
}

void FileTable::begin_drag() {
    std::vector<drag::Item> items;  // from the listing: the drag never asks the file system
    for (const FileEntry& e : selected_entries()) {
        items.push_back({e.path(), e.is_directory()});
    }
    QPointer<FileTable> self(this);
    drag::start(this, items);
    if (self) {
        setState(NoState);
        set_drop_row(-1);
    }
}

void FileTable::dragEnterEvent(QDragEnterEvent* event) {
    dragMoveEvent(event);
}

void FileTable::dragMoveEvent(QDragMoveEvent* event) {
    const QPoint pos = event->position().toPoint();
    const QModelIndex hit = indexAt(pos);
    // over a folder row the drop goes into it; elsewhere (files, empty space) into the tab's folder
    if (hit.isValid() && model_.entry(hit.row()).is_directory() &&
        drag::accept(event, model_.entry(hit.row()).path())) {
        set_drop_row(hit.row());
        return;
    }
    set_drop_row(-1);
    if (!drop_folder_ || !drag::accept(event, drop_folder_())) {
        event->ignore();
    }
}

void FileTable::dragLeaveEvent(QDragLeaveEvent* event) {
    set_drop_row(-1);
    event->accept();
}

void FileTable::dropEvent(QDropEvent* event) {
    set_drop_row(-1);
    if (!drop_sink_) {
        event->ignore();
        return;
    }
    const QPoint pos = event->position().toPoint();
    const QModelIndex hit = indexAt(pos);
    std::filesystem::path target;
    if (hit.isValid() && model_.entry(hit.row()).is_directory() &&
        drag::can_drop(event->mimeData(), model_.entry(hit.row()).path())) {
        target = model_.entry(hit.row()).path();
    } else if (drop_folder_ && drag::can_drop(event->mimeData(), drop_folder_())) {
        target = drop_folder_();
    }
    if (target.empty() || !drag::accept(event, target)) {
        event->ignore();
        return;
    }
    drop_sink_(drag::files(event->mimeData()), target);  // asks Move or Copy later, never inside this event
}

// ---- the selection box ----

QRect FileTable::marquee_rect() const {
    if (!marquee_active_) {
        return {};
    }
    const QRect area = viewport()->rect();
    const int anchor_y = static_cast<int>(anchor_content_y_) - verticalScrollBar()->value();
    const auto clamp = [](int v, int lo, int hi) { return std::max(lo, std::min(hi, v)); };
    const int x1 = clamp(press_pos_.x(), 0, area.right());
    const int x2 = clamp(mouse_pos_.x(), 0, area.right());
    const int y1 = clamp(anchor_y, 0, area.bottom());
    const int y2 = clamp(mouse_pos_.y(), 0, area.bottom());
    return QRect(QPoint(std::min(x1, x2), std::min(y1, y2)), QPoint(std::max(x1, x2), std::max(y1, y2)));
}

void FileTable::marquee_move(const QPoint& pos) {
    mouse_pos_ = pos;
    if (!marquee_active_) {
        if (std::abs(pos.x() - press_pos_.x()) < 4 && std::abs(pos.y() - press_pos_.y()) < 4) {
            return;
        }
        marquee_active_ = true;
        setFocus(Qt::MouseFocusReason);  // the list keeps the keyboard focus
        autoscroll_.start();
    }
    marquee_update();
}

void FileTable::marquee_scroll() {
    const double step = marquee::scroll_step(mouse_pos_.y(), 0, viewport()->height() - 1);
    if (step != 0 && marquee_active_) {
        QScrollBar* bar = verticalScrollBar();
        bar->setValue(bar->value() + static_cast<int>(step < 0 ? std::floor(step) : std::ceil(step)));
        marquee_update();
    }
}

void FileTable::marquee_update() {
    const int count = model_.rowCount();
    const double row_height = verticalHeader()->defaultSectionSize();
    const double mouse_y = mouse_pos_.y() + verticalScrollBar()->value();
    const marquee::Rows rows = marquee::rows_between(anchor_content_y_, mouse_y, row_height, count);
    viewport()->update();
    if (rows == marquee_rows_) {
        return;
    }
    marquee_rows_ = rows;
    select_rows(marquee::selection(marquee_base_, rows, marquee_toggle_));
    const int focus = marquee::focus_row(mouse_y, row_height, count);
    if (focus >= 0) {
        focus_row(focus);
    }
}

void FileTable::marquee_end() {
    autoscroll_.stop();
    marquee_active_ = false;
    viewport()->update();
}

void FileTable::select_rows(const std::vector<bool>& rows) {
    QItemSelection selection;
    int run = -1;
    const int count = std::min(model_.rowCount(), static_cast<int>(rows.size()));
    for (int r = 0; r <= count; ++r) {
        const bool on = r < count && rows[static_cast<std::size_t>(r)];
        if (on && run < 0) {
            run = r;
        } else if (!on && run >= 0) {
            selection.select(model_.index(run, 0), model_.index(r - 1, columns::kCount - 1));
            run = -1;
        }
    }
    selectionModel()->select(selection, QItemSelectionModel::ClearAndSelect);  // one change, not one per row
}

void FileTable::paintEvent(QPaintEvent* event) {
    QTableView::paintEvent(event);
    if (drop_row_ >= 0 || marquee_active_) {
        QPainter p(viewport());
        const QColor accent = palette().color(QPalette::Highlight);
        if (drop_row_ >= 0) {
            const QRect r = visualRect(model_.index(drop_row_, 0));
            p.setPen(QPen(accent, 2));
            p.drawRect(QRect(0, r.top(), viewport()->width() - 1, r.height() - 1));
        }
        if (marquee_active_) {
            QColor fill = accent;
            fill.setAlpha(40);
            p.setPen(QPen(accent, 1, Qt::DotLine));
            p.setBrush(fill);
            p.drawRect(marquee_rect().adjusted(0, 0, -1, -1));
        }
    }
}

}  // namespace fileem::ui
