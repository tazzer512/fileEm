#include "ui/folder_tree.h"

#include <QApplication>
#include <QContextMenuEvent>
#include <QFontMetrics>
#include <QHeaderView>
#include <QMouseEvent>
#include <QPainter>
#include <QScrollBar>
#include <QPolygonF>
#include <QStyledItemDelegate>
#include <QTimer>
#include <chrono>
#include <iterator>

#include "core/fs_util.h"
#include "core/os.h"
#include "ui/dnd.h"
#include "ui/mdi.h"
#include "ui/qt_text.h"

namespace fileem::ui {

namespace fs = std::filesystem;

namespace {

/// Draws the marks the model describes on top of the normal row: a box around the tab's folder, a
/// dashed outline on the item a context menu is open for, a removable drive's eject button and the
/// drive's free space (or "Ejecting…") in muted text. The eject button sits before the free space,
/// which gets cut off first in a narrow tree.
class TreeDelegate final : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;

    static constexpr int kEjectSide = 18;

    /// Where the row's eject button is (empty for rows without one) and where its extra text starts.
    struct Parts {
        QRect eject;
        int extra_x = 0;
    };

    Parts parts(const QStyleOptionViewItem& option, const QModelIndex& index) const {
        QStyleOptionViewItem opt = option;
        initStyleOption(&opt, index);
        const QFontMetrics fm(opt.font);
        const int text_x = opt.rect.left() + (opt.icon.isNull() ? 4 : opt.decorationSize.width() + 10);
        int x = text_x + fm.horizontalAdvance(opt.text) + 8;
        Parts p;
        if (index.data(EjectableRole).toBool()) {
            p.eject = QRect(x, opt.rect.center().y() - kEjectSide / 2 + 1, kEjectSide, kEjectSide);
            x = p.eject.right() + 1;
        }
        p.extra_x = x + 4;
        return p;
    }

    QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const override {
        QSize s = QStyledItemDelegate::sizeHint(option, index);
        const QString extra = index.data(ExtraRole).toString();
        if (!extra.isEmpty()) {
            s.setWidth(s.width() + 12 + QFontMetrics(option.font).horizontalAdvance(extra));
        }
        if (index.data(EjectableRole).toBool()) {
            s.setWidth(s.width() + kEjectSide + 8);
        }
        s.setHeight(std::max(s.height(), 22));
        return s;
    }

    void paint(QPainter* painter, const QStyleOptionViewItem& option, const QModelIndex& index) const override {
        QStyledItemDelegate::paint(painter, option, index);
        const bool selected = option.state & QStyle::State_Selected;
        const QColor text = option.palette.color(selected ? QPalette::HighlightedText : QPalette::Text);
        const Parts p = parts(option, index);
        if (!p.eject.isEmpty()) {
            paint_eject(painter, p.eject, selected, index.data(EjectingRole).toBool());
        }
        const QString extra = index.data(ExtraRole).toString();
        if (!extra.isEmpty()) {
            painter->save();
            QColor muted = text;
            muted.setAlphaF(0.6f);
            painter->setPen(muted);
            painter->drawText(QRect(p.extra_x, option.rect.top(), option.rect.right() - p.extra_x, option.rect.height()),
                              Qt::AlignVCenter | Qt::AlignLeft, extra);
            painter->restore();
        }
        if (index.data(CurrentRole).toBool()) {
            painter->save();
            painter->setPen(QPen(option.palette.color(QPalette::Highlight), 1));
            painter->drawRect(option.rect.adjusted(0, 0, -1, -1));
            painter->restore();
        }
        if (index.data(DropRole).toBool()) {
            painter->save();
            painter->setPen(QPen(option.palette.color(QPalette::Highlight), 2));
            painter->drawRect(option.rect.adjusted(1, 1, -2, -2));
            painter->restore();
        }
        if (index.data(ContextRole).toBool()) {
            painter->save();
            QPen pen(option.palette.color(QPalette::Text), 1, Qt::DashLine);
            painter->setPen(pen);
            painter->drawRect(option.rect.adjusted(0, 0, -1, -1));
            painter->restore();
        }
    }

private:
    /// Java's eject button: the "mdi2e-eject" icon (14 px), disabled while the drive is being ejected.
    static void paint_eject(QPainter* painter, const QRect& r, bool selected, bool disabled) {
        const QRect icon(r.center().x() - 6, r.center().y() - 6, 14, 14);
        mdi::icon("mdi2e-eject").paint(painter, icon, Qt::AlignCenter,
                                         disabled ? QIcon::Disabled : (selected ? QIcon::Selected : QIcon::Normal));
    }
};

}  // namespace

FolderTree::FolderTree(Services& services, std::function<bool()> show_hidden, QWidget* parent)
    : QTreeView(parent), services_(services) {
    setObjectName(QStringLiteral("folder-tree"));
    model_ = std::make_unique<TreeModel>(services, std::move(show_hidden), this);
    // Before setModel, so it runs before the view's own handler, which moves the selection off a removed row (Java's
    // syncChildren is programmatic: the tab's folder was deleted, and the tab goes to the parent by itself).
    connect(model_.get(), &QAbstractItemModel::rowsAboutToBeRemoved, this,
            [this](const QModelIndex& p, int a, int b) {
                if (removing_++ == 0) {
                    const QModelIndexList sel = selectionModel() != nullptr ? selectionModel()->selectedIndexes()
                                                                             : QModelIndexList();
                    selected_removed_ = false;
                    for (QModelIndex i = sel.isEmpty() ? QModelIndex() : sel.first(); i.isValid(); i = i.parent()) {
                        if (i.parent() == p && i.row() >= a && i.row() <= b) {
                            selected_removed_ = true;
                        }
                    }
                }
            });
    setModel(model_.get());
    // after setModel: runs after the view and its selection model are done with the removal
    connect(model_.get(), &QAbstractItemModel::rowsRemoved, this, [this] { removal_done(); });
    setItemDelegate(new TreeDelegate(this));
    setHeaderHidden(true);
    setMinimumWidth(0);
    setUniformRowHeights(true);
    setAnimated(false);
    setAutoScroll(false);  // the tree scrolls by itself, and not after a click (the clicked row stays put)
    setExpandsOnDoubleClick(true);
    setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
    setSelectionMode(QAbstractItemView::SingleSelection);
    setEditTriggers(QAbstractItemView::NoEditTriggers);
    setContextMenuPolicy(Qt::DefaultContextMenu);
    header()->setStretchLastSection(false);
    header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    header()->setMinimumSectionSize(10);

    connect(this, &QTreeView::expanded, this, [this](const QModelIndex& i) { on_expanded(i, true); });
    connect(this, &QTreeView::collapsed, this, [this](const QModelIndex& i) { on_expanded(i, false); });
    connect(selectionModel(), &QItemSelectionModel::selectionChanged, this, [this] { on_selection_changed(); });
    connect(model_.get(), &QAbstractItemModel::rowsAboutToBeRemoved, this,
            [this](const QModelIndex& p, int a, int b) { forget_nodes(p, a, b); });

    for (TreeNode* header_node : {model_->quick_header(), model_->volumes_header()}) {
        header_node->expanded = true;
        QTreeView::setExpanded(model_->index_of(header_node), true);
    }

    // The rest of Quick access reads the file system: in a job, never on the UI thread.
    const fs::path home = os::home();
    setAcceptDrops(true);
    quick_job_ = services_.jobs.io([home](std::stop_token) { return places::quick_access(home); },
                                   [this](std::vector<places::Place> found) { model_->set_quick_access(found); });
}

FolderTree::~FolderTree() {
    quick_job_.cancel();
    quick_job_.wait(std::chrono::seconds(2));
}

bool FolderTree::shown() const {
    return isVisible() && window() != nullptr && window()->isVisible();
}

TreeNode* FolderTree::selected_node() const {
    const QModelIndexList sel = selectionModel()->selectedIndexes();
    return sel.isEmpty() ? nullptr : model_->node(sel.first());
}

TreeNode* FolderTree::node_at(const QPoint& pos) const {
    const QModelIndex i = indexAt(pos);
    return i.isValid() ? model_->node(i) : nullptr;
}

bool FolderTree::node_expanded(const TreeNode* node) const {
    return isExpanded(model_->index_of(node));
}

bool FolderTree::busy() const {
    return revealing_ || model_->loading_count() > 0;
}

void FolderTree::forget_nodes(const QModelIndex& parent, int first, int last) {
    TreeNode* p = model_->node(parent);
    for (int r = first; r <= last; ++r) {
        TreeNode* removed = p->children[static_cast<std::size_t>(r)].get();
        model_->for_each(removed, [this](TreeNode& n) {
            auto_expanded_.erase(&n);
            if (clicked_ == &n) {
                clicked_ = nullptr;
            }
            if (last_selected_ == &n) {
                last_selected_ = nullptr;
            }
        });
    }
}

// ---- expansion ----

void FolderTree::set_node_expanded(TreeNode* node, bool expanded) {
    QTreeView::setExpanded(model_->index_of(node), expanded);
}

void FolderTree::on_expanded(const QModelIndex& index, bool expanded) {
    TreeNode* node = model_->node(index);
    node->expanded = expanded;
    if (!node->is_folder()) {
        return;
    }
    if (auto_expanding_ == 0) {
        auto_expanded_.erase(node);  // the user's choice now: leave it as it is
    }
    if (expanded) {
        model_->load(node, nullptr);
    }
    model_->update_watch(node);
}

// ---- selection: clicking navigates, program changes don't ----

void FolderTree::removal_done() {
    if (--removing_ > 0 || !selected_removed_) {
        return;
    }
    selected_removed_ = false;
    // the selected row went: no neighbour stays selected in its place (a click on it would not navigate); the tab
    // reveals where it goes next
    programmatic_++;
    selectionModel()->clearSelection();
    programmatic_--;
    last_selected_ = nullptr;
}

void FolderTree::on_selection_changed() {
    TreeNode* item = selected_node();
    if (removing_ > 0) {
        last_selected_ = item;
        return;
    }
    // Qt also reports a selection when rows around it come and go (a folder next to it was
    // deleted): only a different item than before is the user's pick.
    const bool same = item == last_selected_;
    last_selected_ = item;
    if (programmatic_ > 0 || same || item == nullptr || item->path.empty()) {
        return;
    }
    if (item->kind == TreeNode::Kind::Recent) {
        emit recent_picked(item->path);  // only previewed: the tab stays where it is
        return;
    }
    clicked_ = item;  // already in view: the reveal after this navigation shouldn't move it
    emit navigate_requested(item->path);
}

void FolderTree::mousePressEvent(QMouseEvent* event) {
    if (event->button() == Qt::RightButton) {
        // A right click must not select (selecting navigates the tab); the context menu outlines the item.
        event->accept();
        return;
    }
    drag_path_.reset();
    if (event->button() == Qt::LeftButton && on_eject_button(event->position().toPoint())) {
        // a press on the eject button must not reach the row: selecting the drive would navigate onto it
        TreeNode* n = node_at(event->position().toPoint());
        if (!model_->data(model_->index_of(n), EjectingRole).toBool()) {
            emit eject_requested(n->path, n->label);
        }
        event->accept();
        return;
    }
    if (event->button() == Qt::LeftButton) {
        TreeNode* n = node_at(event->position().toPoint());
        // folders, Quick access items and bookmarks drag; drives and headers don't
        if (n != nullptr && !n->path.empty() && n->kind != TreeNode::Kind::Volume) {
            drag_path_ = n->path;  // a copy: the model may free the node while the button is held
            press_pos_ = event->position().toPoint();
        }
    }
    QTreeView::mousePressEvent(event);
}

void FolderTree::mouseDoubleClickEvent(QMouseEvent* event) {
    if (on_eject_button(event->position().toPoint())) {
        event->accept();  // not a double click on the drive (that would fold it)
        return;
    }
    if (TreeNode* n = node_at(event->position().toPoint());
        n != nullptr && n->kind == TreeNode::Kind::Recent && event->button() == Qt::LeftButton) {
        const fs::path file = n->path;  // a copy: opening may change the list (and the node)
        emit open_file_requested(file);
        event->accept();
        return;
    }
    QTreeView::mouseDoubleClickEvent(event);
}

QRect FolderTree::eject_button_rect(const TreeNode* node) const {
    const QModelIndex index = model_->index_of(node);
    if (!index.isValid() || !index.data(EjectableRole).toBool()) {
        return {};
    }
    QStyleOptionViewItem opt;
    initViewItemOption(&opt);
    opt.rect = visualRect(index);
    if (opt.rect.isEmpty()) {
        return {};
    }
    return static_cast<const TreeDelegate*>(itemDelegate())->parts(opt, index).eject;
}

bool FolderTree::on_eject_button(const QPoint& pos) const {
    TreeNode* n = node_at(pos);
    return n != nullptr && n->kind == TreeNode::Kind::Volume && n->ejectable && eject_button_rect(n).contains(pos);
}

void FolderTree::mouseMoveEvent(QMouseEvent* event) {
    if (drag_path_ && (event->buttons() & Qt::LeftButton)) {
        if ((event->position().toPoint() - press_pos_).manhattanLength() >= QApplication::startDragDistance()) {
            const fs::path path = *drag_path_;
            drag_path_.reset();
            QPointer<FolderTree> self(this);
            drag::start(this, {{path, true}});
            if (self) {
                setState(NoState);
                model_->set_drop_target(nullptr);
            }
        }
        event->accept();
        return;
    }
    QTreeView::mouseMoveEvent(event);
}

void FolderTree::mouseReleaseEvent(QMouseEvent* event) {
    drag_path_.reset();
    QTreeView::mouseReleaseEvent(event);
}

void FolderTree::dragEnterEvent(QDragEnterEvent* event) {
    dragMoveEvent(event);
}

void FolderTree::dragMoveEvent(QDragMoveEvent* event) {
    TreeNode* n = node_at(event->position().toPoint());
    if (n != nullptr && !n->path.empty() && drag::accept(event, n->path)) {
        model_->set_drop_target(n);
        return;
    }
    model_->set_drop_target(nullptr);
    event->ignore();
}

void FolderTree::dragLeaveEvent(QDragLeaveEvent* event) {
    model_->set_drop_target(nullptr);
    event->accept();
}

void FolderTree::dropEvent(QDropEvent* event) {
    model_->set_drop_target(nullptr);
    TreeNode* n = node_at(event->position().toPoint());
    if (n == nullptr || n->path.empty() || !services_.drop || !drag::accept(event, n->path)) {
        event->ignore();
        return;
    }
    services_.drop(drag::files(event->mimeData()), n->path);  // asks Move or Copy later, never inside this event
}

void FolderTree::keyPressEvent(QKeyEvent* event) {
    if ((event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) && event->modifiers() == Qt::NoModifier) {
        if (TreeNode* n = selected_node(); n != nullptr && n->kind == TreeNode::Kind::Recent) {
            const fs::path file = n->path;
            emit open_file_requested(file);
            event->accept();
            return;
        }
    }
    QTreeView::keyPressEvent(event);
    if (currentIndex().isValid()) {
        scrollTo(currentIndex(), QAbstractItemView::EnsureVisible);  // autoscroll is off: keys move the view
    }
}

void FolderTree::showEvent(QShowEvent* event) {
    QTreeView::showEvent(event);
    // a reveal while hidden doesn't scroll: catch up when the window appears (after its first layout)
    QTimer::singleShot(0, this, [this] {
        if (shown() && model_->current() != nullptr) {
            scroll_to_node(model_->current());
        }
    });
}

void FolderTree::open_context_menu(const QPoint& pos) {
    TreeNode* n = node_at(pos);
    // folders, and the Bookmarks header (Manage bookmarks)
    if (n == nullptr || (n->path.empty() && n != model_->bookmarks_header() && n != model_->recent_header()) ||
        !menu_provider_) {
        return;
    }
    if (context_menu_ != nullptr) {
        context_menu_->close();
    }
    // built now, for this item, and filled before it is shown (a menu that is still empty never opens)
    QMenu* menu = menu_provider_(n);
    if (menu == nullptr) {
        return;
    }
    model_->set_context_target(n);  // outlined while the menu is open; a right click doesn't select
    connect(menu, &QMenu::aboutToHide, this, [this] { model_->set_context_target(nullptr); });
    context_menu_ = menu;
    menu->popup(viewport()->mapToGlobal(pos));
}

void FolderTree::contextMenuEvent(QContextMenuEvent* event) {
    open_context_menu(viewport()->mapFromGlobal(event->globalPos()));
    event->accept();
}

// ---- following the tab ----

void FolderTree::sync_volumes(const std::vector<platform::Volume>& volumes) {
    programmatic_++;
    model_->set_volumes(volumes);
    programmatic_--;
    if (selected_node() == nullptr && !tab_folder_.empty()) {
        reveal(tab_folder_);
    }
}

void FolderTree::sync_bookmarks(const std::vector<std::pair<fs::path, std::string>>& bookmarks) {
    const bool was_shown = model_->bookmarks_shown();
    programmatic_++;  // a removed bookmark that was selected must not navigate anywhere
    model_->set_bookmarks(bookmarks);
    if (!was_shown && model_->bookmarks_shown()) {
        model_->bookmarks_header()->expanded = true;
        QTreeView::setExpanded(model_->index_of(model_->bookmarks_header()), true);
    }
    programmatic_--;
}

void FolderTree::sync_recent(const std::vector<fs::path>& files) {
    programmatic_++;  // a removed recent file that was selected must not show anything
    model_->set_recent(files);
    if (!recent_opened_) {  // open the first time; after that it is the user's to fold
        recent_opened_ = true;
        model_->recent_header()->expanded = true;
        QTreeView::setExpanded(model_->index_of(model_->recent_header()), true);
    }
    programmatic_--;
}

void FolderTree::refresh_dir(const fs::path& dir) {
    std::vector<TreeNode*> matching;
    model_->for_each(model_->root(), [&](TreeNode& n) {
        if (n.is_folder() && n.loaded && n.path == dir) {
            matching.push_back(&n);
        }
    });
    for (TreeNode* n : matching) {
        model_->reload(n);
    }
}

void FolderTree::reveal(const fs::path& dir) {
    if (dir.empty()) {
        return;
    }
    tab_folder_ = dir;
    revealing_ = false;
    TreeNode* from_click = clicked_;
    clicked_ = nullptr;
    TreeNode* selected = selected_node();
    if (selected != nullptr && selected->path == dir) {
        ++reveal_token_;  // a reveal still walking towards an earlier folder must not select that one afterwards
        mark_current(selected);
        if (selected != from_click) {
            scroll_to_node(selected);  // the same folder again (or another tab on it): show it
        }
        return;
    }
    const int token = ++reveal_token_;
    TreeNode* best = nullptr;
    std::ptrdiff_t best_depth = -1;
    for (const auto& v : model_->volumes_header()->children) {
        if (v->kind != TreeNode::Kind::Volume) {
            continue;
        }
        const std::ptrdiff_t depth = std::distance(v->path.begin(), v->path.end());
        if (fs_util::is_same_or_inside(dir, v->path) && depth > best_depth) {
            best = v.get();
            best_depth = depth;
        }
    }
    if (best == nullptr) {
        programmatic_++;
        selectionModel()->clearSelection();
        programmatic_--;
        mark_current(nullptr);
        return;
    }
    std::vector<fs::path> names;
    if (dir != best->path) {
        for (const fs::path& part : dir.lexically_relative(best->path)) {
            if (!part.empty() && part != ".") {
                names.push_back(part);
            }
        }
    }
    revealing_ = true;
    step(best, names, 0, token);
}

void FolderTree::step(TreeNode* item, const std::vector<fs::path>& names, std::size_t i, int token) {
    if (token != reveal_token_) {
        return;
    }
    if (i == names.size()) {
        select(item);
        return;
    }
    model_->load(item, [this, item, names, i, token] {
        if (token != reveal_token_) {
            return;
        }
        const fs::path next = item->path / names[i];
        for (const auto& c : item->children) {
            if (c->kind == TreeNode::Kind::Folder && c->path == next) {
                if (!item->expanded) {
                    auto_expanding_++;
                    set_node_expanded(item, true);
                    auto_expanding_--;
                    auto_expanded_.insert(item);
                }
                step(c.get(), names, i + 1, token);
                return;
            }
        }
        select(item);  // the folder isn't (or no longer) below it: show the nearest one
    });
}

void FolderTree::select(TreeNode* item) {
    revealing_ = false;
    mark_current(item);
    programmatic_++;
    selectionModel()->setCurrentIndex(model_->index_of(item), QItemSelectionModel::ClearAndSelect);
    programmatic_--;
    scroll_to_node(item);
}

bool FolderTree::is_on_path(const TreeNode* t, const TreeNode* item) {
    for (const TreeNode* i = item; i != nullptr; i = i->parent) {
        if (i == t) {
            return true;
        }
    }
    return false;
}

void FolderTree::mark_current(TreeNode* item) {
    model_->set_current(item);
    if (!shown()) {
        return;  // folds up at the next change while shown
    }
    programmatic_++;
    auto_expanding_++;
    for (auto it = auto_expanded_.begin(); it != auto_expanded_.end();) {
        TreeNode* t = *it;
        if (!is_on_path(t, item)) {
            it = auto_expanded_.erase(it);
            set_node_expanded(t, false);
        } else {
            ++it;
        }
    }
    auto_expanding_--;
    programmatic_--;
}

// ---- scrolling ----

void FolderTree::ensure_visible_row(TreeNode* item, int context_rows) {
    const QModelIndex index = model_->index_of(item);
    if (!index.isValid()) {
        return;
    }
    doItemsLayout();
    const QRect r = visualRect(index);
    if (r.isEmpty()) {
        return;
    }
    if (r.top() > 0 && r.bottom() < viewport()->height() - 1) {
        return;  // already fully on screen
    }
    const int target = std::max(0, r.top() + verticalScrollBar()->value() - context_rows * r.height());
    if (verticalScrollBar()->value() != target) {
        verticalScrollBar()->setValue(target);
        scroll_count_++;
    }
}

void FolderTree::scroll_sideways(TreeNode* item) {
    QScrollBar* bar = horizontalScrollBar();
    if (bar == nullptr || bar->maximum() <= bar->minimum()) {
        return;
    }
    const QModelIndex index = model_->index_of(item);
    const QRect r = visualRect(index);  // starts where the name's icon starts (after the indentation)
    if (r.isEmpty()) {
        return;
    }
    const int slack = 24;  // keeps the disclosure arrow in view
    const int view = viewport()->width();
    if (r.left() < slack || r.left() + std::min(r.width(), 120) > view) {
        const int x = bar->value() + r.left() - slack;
        bar->setValue(std::max(bar->minimum(), std::min(bar->maximum(), x)));
        scroll_count_++;
    }
}

void FolderTree::scroll_to_node(TreeNode* item) {
    if (item == nullptr || !shown()) {
        return;
    }
    ensure_visible_row(item, 3);
    doItemsLayout();
    scroll_sideways(item);
    // Rows just expanded and the horizontal range (it follows the widest row on screen) may only
    // settle in later layout passes: look again a few times.
    for (int pass = 1; pass <= 3; ++pass) {
        QTimer::singleShot(0, this, [this, item, pass] {
            if (model_->current() != item || !shown()) {
                return;
            }
            ensure_visible_row(item, 3);  // a no-op when it is in view
            doItemsLayout();
            scroll_sideways(item);
            static_cast<void>(pass);
        });
    }
}

}  // namespace fileem::ui
