#include "ui/file_table.h"

#include <QAction>
#include <QHeaderView>
#include <QItemSelection>
#include <QKeyEvent>
#include <QContextMenuEvent>
#include <QMouseEvent>
#include <algorithm>
#include <unordered_set>

#include "core/text.h"
#include "ui/qt_text.h"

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
}

void FileTable::set_column_width(Column column, int width) {
    horizontalHeader()->resizeSection(columns::index(column), width);  // sectionResized saves it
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

void FileTable::toggle_focused() {
    type_ahead_.reset();  // the next letter starts a new name
    const int row = focused_row();
    if (row < 0) {
        return;
    }
    selectionModel()->select(model_.index(row, 0), QItemSelectionModel::Toggle | QItemSelectionModel::Rows);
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
            select_only(r);
            ensure_visible(r);
            break;
        }
    }
}

void FileTable::keyPressEvent(QKeyEvent* event) {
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
    if (event->button() == Qt::RightButton) {
        right_press(event->position().toPoint());
        event->accept();
        return;
    }
    QTableView::mousePressEvent(event);
    if (!(event->modifiers() & Qt::ShiftModifier)) {
        const QModelIndex i = indexAt(event->position().toPoint());
        anchor_ = i.isValid() ? model_.index(i.row(), 0) : QModelIndex();
    }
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

}  // namespace fileem::ui
