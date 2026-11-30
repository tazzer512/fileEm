#include "ui/explorer_side.h"

#include <QApplication>
#include <QContextMenuEvent>
#include <QHBoxLayout>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPointer>
#include <QTabBar>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <algorithm>

#include "core/fs_util.h"
#include "core/os.h"
#include "core/text.h"
#include "ui/mdi.h"
#include "ui/qt_text.h"

namespace fileem::ui {

namespace fs = std::filesystem;

/// The line along the top of the active side (the palette's highlight colour; nothing when inactive).
class AccentBar final : public QWidget {
public:
    explicit AccentBar(QWidget* parent) : QWidget(parent) {
        setFixedHeight(3);
        setObjectName(QStringLiteral("side-accent"));
    }
    void set_on(bool on) {
        if (on != on_) {
            on_ = on;
            update();
        }
    }
    bool on() const { return on_; }

protected:
    void paintEvent(QPaintEvent*) override {
        if (on_) {
            QPainter(this).fillRect(rect(), palette().color(QPalette::Highlight));
        }
    }

private:
    bool on_ = false;
};

ExplorerSide::ExplorerSide(Services& services, std::function<bool()> show_hidden, const std::string& id,
                           QWidget* parent)
    : QWidget(parent), services_(services), show_hidden_(std::move(show_hidden)), id_(id) {
    setObjectName(QStringLiteral("explorer-side"));

    tree_ = new FolderTree(services, show_hidden_);
    tabs_ = new QTabWidget;
    tabs_->setObjectName(QStringLiteral("tabs"));
    tabs_->setDocumentMode(true);
    tabs_->setTabsClosable(true);
    tabs_->setMovable(true);  // drag to reorder
    tabs_->setUsesScrollButtons(true);
    tabs_->setIconSize(QSize(14, 14));  // Java's tab graphic: a 14 px folder
    tabs_->setMinimumWidth(kMinListWidth);
    tabs_->tabBar()->setFocusPolicy(Qt::NoFocus);  // a click on a tab leaves the focus in the list
    tabs_->tabBar()->setContextMenuPolicy(Qt::CustomContextMenu);
    tabs_->tabBar()->setElideMode(Qt::ElideRight);
    tabs_->tabBar()->installEventFilter(this);
    auto* plus = new QToolButton;
    plus->setObjectName(QStringLiteral("new-tab"));
    plus->setText(QStringLiteral("+"));  // the accessible name; the button shows Java's plus icon
    plus->setIcon(mdi::icon("mdi2p-plus"));
    plus->setIconSize(QSize(14, 14));
    plus->setProperty("icon-id", mdi::id("mdi2p-plus"));
    plus->setToolTip(QStringLiteral("New tab (Ctrl+T)"));
    plus->setAutoRaise(true);
    plus->setFocusPolicy(Qt::NoFocus);
    tabs_->setCornerWidget(plus, Qt::TopRightCorner);

    splitter_ = new QSplitter(Qt::Horizontal);
    splitter_->setObjectName(QStringLiteral("sides-split"));
    tree_->setMinimumWidth(100);
    splitter_->addWidget(tree_);
    splitter_->addWidget(tabs_);
    splitter_->setStretchFactor(0, 0);
    splitter_->setStretchFactor(1, 1);
    splitter_->setCollapsible(0, false);
    splitter_->setCollapsible(1, false);
    splitter_->setChildrenCollapsible(false);

    accent_ = new AccentBar(this);
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addWidget(accent_);
    layout->addWidget(splitter_, 1);

    connect(tree_, &FolderTree::navigate_requested, this, [this](const fs::path& p) { active_tab()->navigate_to(p); });
    connect(tree_, &FolderTree::open_in_new_tab_requested, this, [this](const fs::path& p) { new_tab(p, true); });
    connect(plus, &QToolButton::clicked, this, [this] {
        const fs::path dir = active_tab()->current_dir();
        new_tab(dir.empty() ? os::home() : dir, true);
    });
    connect(tabs_, &QTabWidget::currentChanged, this, [this](int) {
        FileTab* t = active_tab();
        if (t != nullptr && !t->current_dir().empty()) {
            tree_->reveal(t->current_dir());
        }
        emit active_tab_changed(t);
    });
    connect(tabs_, &QTabWidget::tabCloseRequested, this, [this](int i) { tab_closed_by_user(i); });
    connect(tabs_->tabBar(), &QWidget::customContextMenuRequested, this, [this](const QPoint& p) { show_tab_menu(p); });

    restore(*services.session);
}

ExplorerSide::~ExplorerSide() = default;

void ExplorerSide::set_menus(FileMenu file, TreeMenu tree) {
    file_menu_ = std::move(file);
    tree_->set_menu_provider(std::move(tree));
}

// ---- tabs ----

FileTab* ExplorerSide::active_tab() const {
    return qobject_cast<FileTab*>(tabs_->currentWidget());
}

std::vector<FileTab*> ExplorerSide::tabs() const {
    std::vector<FileTab*> out;
    for (int i = 0; i < tabs_->count(); ++i) {
        out.push_back(qobject_cast<FileTab*>(tabs_->widget(i)));
    }
    return out;
}

FileTab* ExplorerSide::new_tab(const fs::path& dir, bool select) {
    const FileTab* from = active_tab();
    auto* tab = new FileTab(services_, show_hidden_, dir);
    if (from != nullptr) {
        tab->set_view_mode(from->view_mode());  // new tabs open in the view you're using (not its sizes: Java)
    }
    const int index = tabs_->addTab(tab, mdi::for_category(file_types::Category::Folder), QString());
    update_title(tab);
    tab->set_menu_provider([this, tab]() -> QMenu* { return file_menu_ ? file_menu_(tab) : nullptr; });
    connect(tab, &FileTab::navigated, this, [this](FileTab* t) {
        update_title(t);
        if (t == active_tab()) {
            tree_->reveal(t->current_dir());
            emit tab_navigated(t);
        }
    });
    connect(tab, &FileTab::history_changed, this, [this, tab] {
        if (tab == active_tab()) {
            emit tab_history_changed(tab);
        }
    });
    connect(tab, &FileTab::selection_changed, this, [this, tab] { emit tab_selection_changed(tab); });
    connect(tab, &FileTab::open_requested, this, [this, tab] {
        if (tab == active_tab()) {
            emit open_requested();
        }
    });
    if (select) {
        tabs_->setCurrentIndex(index);
        QPointer<FileTab> guard(tab);
        QTimer::singleShot(0, tab, [guard] {
            if (guard) {
                guard->focus_table();
            }
        });
    }
    return tab;
}

void ExplorerSide::update_title(FileTab* tab) {
    const int i = tabs_->indexOf(tab);
    if (i < 0) {
        return;
    }
    const fs::path& dir = tab->saved_dir();
    tabs_->setTabText(i, plain_text(dir.empty() ? "" : fs_util::display_name(dir)));
    tabs_->setTabToolTip(i, plain_tooltip(qstr(fs_util::to_utf8(dir))));
}

QString ExplorerSide::tab_title(int index) const {
    return tabs_->tabText(index);
}

void ExplorerSide::close_tab(FileTab* tab) {
    const int i = tabs_->indexOf(tab);
    if (i < 0 || tabs_->count() <= 1) {
        return;
    }
    // Removing the shown page hides it, and the hide hands the focus to the next widget in the chain (the
    // tree, maybe of the other side: the active side follows focus). So the neighbour is shown first, while
    // the old page still holds the focus, and the focus is put in its list.
    const bool had_focus = tab->isAncestorOf(QApplication::focusWidget());
    if (tab == active_tab()) {
        tabs_->setCurrentIndex(i == tabs_->count() - 1 ? i - 1 : i + 1);
        if (had_focus) {
            active_tab()->focus_table();
        }
    }
    tabs_->removeTab(i);
    tab->release();
    delete tab;  // stops its jobs and its watch, without waiting for them
}

void ExplorerSide::close_active_tab() {
    if (FileTab* t = active_tab()) {
        close_tab(t);
    }
}

void ExplorerSide::tab_closed_by_user(int index) {
    if (auto* t = qobject_cast<FileTab*>(tabs_->widget(index))) {
        close_tab(t);
    }
}

void ExplorerSide::select_tab(FileTab* tab) {
    const int i = tabs_->indexOf(tab);
    if (i >= 0) {
        tabs_->setCurrentIndex(i);
    }
}

void ExplorerSide::move_tab(int from, int to) {
    tabs_->tabBar()->moveTab(from, to);
}

std::unique_ptr<QMenu> ExplorerSide::tab_menu(FileTab* tab) {
    auto menu = std::make_unique<QMenu>(this);
    menu->setObjectName(QStringLiteral("tab-menu"));
    QPointer<FileTab> t(tab);
    const bool several = tabs_->count() > 1;
    connect(menu->addAction(QStringLiteral("Duplicate tab")), &QAction::triggered, this, [this, t] {
        if (t) {
            new_tab(t->saved_dir(), true);
        }
    });
    connect(menu->addAction(QStringLiteral("Open in other side")), &QAction::triggered, this, [this, t] {
        if (t) {
            emit open_in_other_side_requested(t->saved_dir());
        }
    });
    menu->addSeparator();
    QAction* close = menu->addAction(QStringLiteral("Close tab"));
    close->setEnabled(several);
    connect(close, &QAction::triggered, this, [this, t] {
        if (t) {
            close_tab(t);
        }
    });
    QAction* others = menu->addAction(QStringLiteral("Close other tabs"));
    others->setEnabled(several);
    connect(others, &QAction::triggered, this, [this, t] {
        for (FileTab* other : tabs()) {
            if (t && other != t) {
                close_tab(other);
            }
        }
    });
    return menu;
}

void ExplorerSide::show_tab_menu(const QPoint& pos) {
    const int i = tabs_->tabBar()->tabAt(pos);
    auto* tab = i < 0 ? nullptr : qobject_cast<FileTab*>(tabs_->widget(i));
    if (tab == nullptr) {
        return;
    }
    QMenu* menu = tab_menu(tab).release();
    menu->setAttribute(Qt::WA_DeleteOnClose);
    menu->popup(tabs_->tabBar()->mapToGlobal(pos));
}

bool ExplorerSide::eventFilter(QObject* watched, QEvent* event) {
    if (watched == tabs_->tabBar() && event->type() == QEvent::MouseButtonRelease) {
        auto* e = static_cast<QMouseEvent*>(event);
        if (e->button() == Qt::MiddleButton) {  // middle-click closes the tab under the pointer
            const int i = tabs_->tabBar()->tabAt(e->position().toPoint());
            if (i >= 0) {
                QTimer::singleShot(0, this, [this, i] {
                    if (i < tabs_->count()) {
                        tab_closed_by_user(i);
                    }
                });
            }
            return true;
        }
    }
    return QWidget::eventFilter(watched, event);
}

// ---- state ----

void ExplorerSide::set_active(bool active) {
    active_ = active;
    accent_->set_on(active);
}

void ExplorerSide::set_tree_width(int width) {
    wanted_tree_width_ = std::max(100, width);
    if (tree_width_applied_ || splitter_->width() > 0) {
        tree_width_applied_ = true;
        splitter_->setSizes({wanted_tree_width_, std::max(1, splitter_->width() - wanted_tree_width_)});
    }
}

int ExplorerSide::tree_width() const {
    return tree_width_applied_ ? splitter_->sizes().value(0) : wanted_tree_width_;
}

void ExplorerSide::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    // the tree's width is only known in pixels once there is a width to divide (the splitter keeps
    // proportions until then)
    if (!tree_width_applied_ && splitter_->width() > 1) {
        tree_width_applied_ = true;
        splitter_->setSizes({wanted_tree_width_, std::max(1, splitter_->width() - wanted_tree_width_)});
    }
}

void ExplorerSide::restore(const Session& s) {
    const int count = s.get_int(id_ + ".tabs", 0);
    const int selected = s.get_int(id_ + ".selected", 0);
    for (int i = 0; i < count; ++i) {
        const auto saved = s.get(id_ + ".tab." + std::to_string(i));
        if (!saved || text::is_blank(*saved)) {
            continue;
        }
        FileTab* t = new_tab(fs_util::from_utf8(*saved), false);
        // what the session says, not what new_tab inherited from the tab before (Java: ViewMode.byId(null) = Details)
        t->set_size_steps(s.get(id_ + ".tab." + std::to_string(i) + ".size", ""));
        const std::string view = s.get(id_ + ".tab." + std::to_string(i) + ".view", "");
        t->set_view_id(view.empty() ? "details" : view);
    }
    if (tabs_->count() == 0) {
        new_tab(os::home(), false);
    }
    tabs_->setCurrentIndex(std::max(0, std::min(selected, tabs_->count() - 1)));
    set_tree_width(s.get_int(id_ + ".treeWidth", kDefaultTreeWidth));
}

void ExplorerSide::save(Session& s) const {
    s.remove_prefix(id_ + ".tab.");
    const std::vector<FileTab*> all = tabs();
    s.put_int(id_ + ".tabs", static_cast<long long>(all.size()));
    for (std::size_t i = 0; i < all.size(); ++i) {
        const std::string key = id_ + ".tab." + std::to_string(i);
        const fs::path& dir = all[i]->saved_dir();
        s.put(key, fs_util::to_utf8(dir.empty() ? os::home() : dir));
        s.put(key + ".view", all[i]->view_id());
        if (!all[i]->size_steps().empty()) {
            s.put(key + ".size", all[i]->size_steps());
        }
    }
    s.put_int(id_ + ".selected", std::max(0, tabs_->currentIndex()));
    if (tree_width() > 0) {
        s.put_int(id_ + ".treeWidth", tree_width());
    }
}

void ExplorerSide::update_predicates() {
    for (FileTab* t : tabs()) {
        t->update_predicate();
    }
}

void ExplorerSide::refresh_dir(const fs::path& dir) {
    for (FileTab* t : tabs()) {
        if (!t->current_dir().empty() && t->current_dir() == dir) {
            t->refresh();
        }
    }
    tree_->refresh_dir(dir);
}

bool ExplorerSide::busy() const {
    for (const FileTab* t : tabs()) {
        if (t->busy()) {
            return true;
        }
    }
    return tree_->busy();
}

}  // namespace fileem::ui
