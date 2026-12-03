#pragma once
// The folder tree widget (port of FolderTree): Quick access, bookmarks and drives, following the tab's folder.
// Clicking a folder asks the active tab to open it; the tab's navigations come back through
// reveal(), which expands the tree down to the folder, marks it (boxed, its path bold) and folds
// the branches the tree itself opened for earlier folders. Every selection change the program makes
// is "programmatic" and never navigates.

#include <QMenu>
#include <QPointer>
#include <QTreeView>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <set>
#include <vector>

#include "platform/volumes.h"
#include "ui/tree_model.h"

namespace fileem::ui {

class FolderTree : public QTreeView {
    Q_OBJECT

public:
    FolderTree(Services& services, std::function<bool()> show_hidden, QWidget* parent = nullptr);
    ~FolderTree() override;

    TreeModel& tree_model() { return *model_; }

    /// Shows `volumes` under the Computer header; reveals the tab's folder when nothing is selected yet.
    void sync_volumes(const std::vector<platform::Volume>& volumes);
    /// Mirrors the bookmarks (path, name) in their own section, shown only while there are any.
    void sync_bookmarks(const std::vector<std::pair<std::filesystem::path, std::string>>& bookmarks);
    /// Mirrors the recent files in their section at the top (C++ only), shown only while there are any.
    void sync_recent(const std::vector<std::filesystem::path>& files);
    /// The drives' eject state changed (redraw, watches).
    void ejecting_changed() { model_->ejecting_changed(); }
    /// The eject button of a removable drive's row, in viewport coordinates; empty when it has none or is scrolled away.
    QRect eject_button_rect(const TreeNode* node) const;
    /// Expands the tree down to `dir` and selects it, without navigating.
    void reveal(const std::filesystem::path& dir);
    /// Reloads the loaded items that show `dir`.
    void refresh_dir(const std::filesystem::path& dir);
    void reload_all() { model_->reload_all(); }
    /// Where the tab is (for the reveal after the drives arrive).
    void set_tab_folder(const std::filesystem::path& dir) { tab_folder_ = dir; }

    /// The item the tab's folder is marked on, the selected item.
    TreeNode* current_node() const { return model_->current(); }
    TreeNode* selected_node() const;
    TreeNode* node_at(const QPoint& viewport_pos) const;
    bool node_expanded(const TreeNode* node) const;
    /// What the user does with the disclosure arrows (the driver uses the same calls).
    void set_node_expanded(TreeNode* node, bool expanded);
    /// Scrolls the item into view: a few rows below the top, and sideways for a deep folder.
    void scroll_to_node(TreeNode* node);
    /// Builds the menu of an item for a request (the window knows the commands); null for no menu.
    using MenuProvider = std::function<QMenu*(TreeNode*)>;
    void set_menu_provider(MenuProvider provider) { menu_provider_ = std::move(provider); }
    /// The context menu that is open, if any.
    QMenu* context_menu() const { return context_menu_; }
    /// Opens the context menu for the item at `viewport_pos` (what a right click does).
    void open_context_menu(const QPoint& viewport_pos);
    /// Loading or revealing is still going on.
    bool busy() const;
    /// Whether the tree is on screen (scrolling and folding only happen then).
    bool shown() const;
    /// How many times the tree scrolled by itself since the last reset (tests).
    int scroll_count() const { return scroll_count_; }

signals:
    void navigate_requested(const std::filesystem::path& dir);
    /// A recent file was picked (C++ only): it is previewed; the tab doesn't move.
    void recent_picked(const std::filesystem::path& file);
    /// A recent file was double-clicked or Enter was pressed on it: it opens.
    void open_file_requested(const std::filesystem::path& file);
    void open_in_new_tab_requested(const std::filesystem::path& dir);
    /// The eject button of a drive was pressed.
    void eject_requested(const std::filesystem::path& root, const std::string& label);

protected:
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dragMoveEvent(QDragMoveEvent* event) override;
    void dragLeaveEvent(QDragLeaveEvent* event) override;
    void dropEvent(QDropEvent* event) override;
    void contextMenuEvent(QContextMenuEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void showEvent(QShowEvent* event) override;

private:
    void step(TreeNode* item, const std::vector<std::filesystem::path>& names, std::size_t i, int token);
    void select(TreeNode* item);
    void mark_current(TreeNode* item);
    void ensure_visible_row(TreeNode* item, int context_rows);
    void scroll_sideways(TreeNode* item);
    void on_expanded(const QModelIndex& index, bool expanded);
    void on_selection_changed();
    void forget_nodes(const QModelIndex& parent, int first, int last);
    void removal_done();
    static bool is_on_path(const TreeNode* t, const TreeNode* item);
    bool on_eject_button(const QPoint& pos) const;

    Services& services_;
    std::unique_ptr<TreeModel> model_;
    int programmatic_ = 0;
    int auto_expanding_ = 0;
    int reveal_token_ = 0;
    int scroll_count_ = 0;
    bool revealing_ = false;
    /// Items reveal() expanded (not the user): collapsed again once the path leaves them.
    std::set<TreeNode*> auto_expanded_;
    /// The item the user just picked in the tree, until the navigation it started is revealed.
    TreeNode* clicked_ = nullptr;
    /// The item that was selected after the last selection change.
    TreeNode* last_selected_ = nullptr;
    /// Rows are being removed: Qt moves the selection off a removed row to a neighbour, which is no pick of the user's.
    int removing_ = 0;
    /// The selected row is among the ones being removed.
    bool selected_removed_ = false;
    std::filesystem::path tab_folder_;
    QPointer<QMenu> context_menu_;
    MenuProvider menu_provider_;
    JobHandle quick_job_;
    /// The folder a press armed for a file drag (cleared by the release or when the drag starts).
    std::optional<std::filesystem::path> drag_path_;
    QPoint press_pos_;
    bool recent_opened_ = false;
};

}  // namespace fileem::ui
