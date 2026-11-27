#pragma once
// One side of the window (port of ExplorerSide): the folder tree and a strip of tabs next to it,
// each tab a FileTab. The window has two of them (the second is the Commander-style side, shown with
// F9); the active side carries an accent line and receives the commands. A side keeps its own part of
// the session: `<id>.tabs`, `<id>.selected`, `<id>.tab.<i>` (+ `.view`, `.size`) and `<id>.treeWidth`.

#include <QSplitter>
#include <QTabWidget>
#include <QWidget>
#include <filesystem>
#include <functional>
#include <memory>
#include <vector>

#include "ui/file_tab.h"
#include "ui/folder_tree.h"

class QMenu;

namespace fileem::ui {

class AccentBar;

class ExplorerSide : public QWidget {
    Q_OBJECT

public:
    static constexpr int kDefaultTreeWidth = 240;
    /// The file list never gets narrower than this: the tree gives way first (a narrow dual window).
    static constexpr int kMinListWidth = 150;

    /// `id` is "left" or "right": the prefix of the session keys. The tabs of the last session
    /// (or one on the home folder) are opened.
    ExplorerSide(Services& services, std::function<bool()> show_hidden, const std::string& id,
                 QWidget* parent = nullptr);
    ~ExplorerSide() override;

    FolderTree& tree() { return *tree_; }
    /// The selected tab (never null: a side always has a tab).
    FileTab* active_tab() const;
    std::vector<FileTab*> tabs() const;
    int tab_count() const { return tabs_->count(); }
    QSplitter* splitter() const { return splitter_; }
    QTabWidget* tab_widget() const { return tabs_; }
    QTabBar* tab_bar() const { return tabs_->tabBar(); }
    const std::string& id() const { return id_; }

    // ---- tabs ----
    /// Opens a tab on `dir` (next to the others, in the view of the active tab) and, when `select`,
    /// shows it and focuses its list.
    FileTab* new_tab(const std::filesystem::path& dir, bool select);
    /// Closes a tab; the last one is never closed.
    void close_tab(FileTab* tab);
    void close_active_tab();
    void select_tab(FileTab* tab);
    /// Moves a tab to a new place in the strip (what dragging it does).
    void move_tab(int from, int to);
    /// What the tab strip shows for a tab, and the menu a right click opens (built per request).
    QString tab_title(int index) const;
    std::unique_ptr<QMenu> tab_menu(FileTab* tab);

    /// The context menus: built per request by the window (it knows the commands). The file menu gets the
    /// tab the click was in, the tree's gets the item.
    using FileMenu = std::function<QMenu*(FileTab*)>;
    using TreeMenu = std::function<QMenu*(TreeNode*)>;
    void set_menus(FileMenu file, TreeMenu tree);

    // ---- state ----
    void set_active(bool active);
    bool is_active() const { return active_; }
    /// The tree width in pixels; before the side is laid out the width it will get.
    void set_tree_width(int width);
    int tree_width() const;
    /// Puts this side's state into the session (every tab, the selected one, the tree's width).
    void save(Session& session) const;
    /// The hidden-files switch changed: every tab filters again.
    void update_predicates();
    /// Reloads the tabs showing `dir` and the tree items for it.
    void refresh_dir(const std::filesystem::path& dir);
    /// Any tab or the tree is still loading.
    bool busy() const;

signals:
    /// The active tab completed a navigation.
    void tab_navigated(FileTab* tab);
    /// The shown tab changed (switched, opened, closed).
    void active_tab_changed(FileTab* tab);
    /// The active tab's back/forward/up state changed.
    void tab_history_changed(FileTab* tab);
    /// The selection or focus of one of the tabs changed (the window forwards the active tab's to the preview).
    void tab_selection_changed(FileTab* tab);
    void open_requested();
    void open_in_other_side_requested(const std::filesystem::path& dir);

protected:
    void resizeEvent(QResizeEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void restore(const Session& session);
    void tab_closed_by_user(int index);
    void update_title(FileTab* tab);
    void show_tab_menu(const QPoint& pos);

    Services& services_;
    std::function<bool()> show_hidden_;
    std::string id_;
    bool active_ = false;
    FolderTree* tree_ = nullptr;
    QTabWidget* tabs_ = nullptr;
    QSplitter* splitter_ = nullptr;
    AccentBar* accent_ = nullptr;
    int wanted_tree_width_ = kDefaultTreeWidth;
    bool tree_width_applied_ = false;
    FileMenu file_menu_;
};

}  // namespace fileem::ui
