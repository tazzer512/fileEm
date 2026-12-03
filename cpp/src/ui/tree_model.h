#pragma once
// The folder tree's model (port of FolderTree's FolderItem and TreeNode): the Quick access, Bookmarks
// (only while there are bookmarks) and Computer sections and the folders below them. Folders load their subfolders lazily in a job (a
// "Loading..." row stands in until they are there), are updated with minimal changes so expansion
// and selection survive, and are watched while loaded and expanded.

#include <QAbstractItemModel>
#include <QIcon>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "core/jobs.h"
#include "core/places.h"
#include "platform/dir_watcher.h"
#include "platform/volumes.h"
#include "ui/services.h"

namespace fileem::ui {

enum TreeRole {
    NodePathRole = Qt::UserRole + 1,  // the folder's path as QString (empty for headers)
    ExtraRole,                        // "52 GB free of 500 GB" for drives
    KindRole,                         // TreeNode::Kind as int
    CurrentRole,                      // the tab's folder: boxed
    OnPathRole,                       // the tab's folder or one of its parents: bold
    ContextRole,                      // the item a context menu is open for: outlined
    DropRole,                         // the item a drag is over: marked as the drop target
    EjectableRole,
    EjectingRole,                     // a drive being ejected: "Ejecting…", its eject button disabled
};

struct TreeNode {
    enum class Kind { Header, Quick, Volume, Folder, Loading, Bookmark, Recent, Note };  // C++ only: Recent (a file), Note (a hint row)

    TreeNode(Kind k, std::filesystem::path p, std::string l) : kind(k), path(std::move(p)), label(std::move(l)) {}
    ~TreeNode();
    TreeNode(const TreeNode&) = delete;
    TreeNode& operator=(const TreeNode&) = delete;

    bool is_folder() const {
        return kind == Kind::Quick || kind == Kind::Volume || kind == Kind::Folder || kind == Kind::Bookmark;
    }
    int row() const;

    Kind kind;
    std::filesystem::path path;
    std::string label;
    std::string extra;
    /// Headers, Quick access and drives: the Java icon literal (folders and bookmarks have theirs by kind).
    std::string icon;
    bool ejectable = false;
    TreeNode* parent = nullptr;
    std::vector<std::unique_ptr<TreeNode>> children;

    // folder state
    bool loaded = false;
    bool loading = false;
    /// A reload asked for while loading: the running one may have read the folder too early.
    bool reload_pending = false;
    bool expanded = false;
    bool watched = false;
    JobHandle fetch_job;
    JobHandle watch_job;
    platform::WatchHandle watch;
    std::vector<std::function<void()>> waiting;
    /// Expires with the node: what may run after it (a watch listener) checks it on the UI thread.
    std::shared_ptr<void> alive = std::make_shared<char>(0);
};

class TreeModel : public QAbstractItemModel {
    Q_OBJECT

public:
    TreeModel(Services& services, std::function<bool()> show_hidden, QObject* parent = nullptr);
    ~TreeModel() override;

    QModelIndex index(int row, int column, const QModelIndex& parent = {}) const override;
    QModelIndex parent(const QModelIndex& child) const override;
    int rowCount(const QModelIndex& parent = {}) const override;
    int columnCount(const QModelIndex& parent = {}) const override;
    bool hasChildren(const QModelIndex& parent = {}) const override;
    QVariant data(const QModelIndex& index, int role) const override;
    Qt::ItemFlags flags(const QModelIndex& index) const override;

    TreeNode* node(const QModelIndex& index) const;
    QModelIndex index_of(const TreeNode* node) const;
    TreeNode* root() const { return root_.get(); }
    TreeNode* quick_header() const { return quick_header_; }
    TreeNode* volumes_header() const { return volumes_header_; }
    /// The Bookmarks header: in the tree (row 1) only while there are bookmarks.
    TreeNode* bookmarks_header() const { return bookmarks_header_; }
    bool bookmarks_shown() const { return bookmarks_header_->parent != nullptr; }
    /// The Recent files header (C++ only): always first in the tree; while it has no files, a hint row.
    TreeNode* recent_header() const { return recent_header_; }
    /// The first loaded folder item showing `dir` (Quick access items too), or null. Items in the Bookmarks section
    /// count only when no other item shows it: a bookmark is a shortcut to a folder, not the folder's own item.
    TreeNode* find(const std::filesystem::path& dir) const;
    /// Whether `node` is a bookmark or a folder below one.
    bool is_in_bookmarks(const TreeNode* node) const;
    /// Visits every node below `from`.
    void for_each(TreeNode* from, const std::function<void(TreeNode&)>& visit) const;

    void set_quick_access(const std::vector<places::Place>& places);
    void set_volumes(const std::vector<platform::Volume>& volumes);
    /// Mirrors the bookmark list (label = the bookmark's name); the section leaves the tree while it is empty.
    void set_bookmarks(const std::vector<std::pair<std::filesystem::path, std::string>>& bookmarks);
    /// Mirrors the recent files (newest first); with none the section shows "Files you open appear here".
    void set_recent(const std::vector<std::filesystem::path>& files);
    /// The drives' eject state changed: redraws them and starts or stops the watches (a watch can keep a drive busy).
    void ejecting_changed();
    /// The folders being watched now (their watch asked for or registered).
    std::vector<std::filesystem::path> watched_paths() const;

    /// Loads the subfolders of `folder` (once) and then calls `then`.
    void load(TreeNode* folder, std::function<void()> then);
    void reload(TreeNode* folder);
    /// Starts or stops the folder's watch after it was loaded, expanded or collapsed.
    void update_watch(TreeNode* folder);
    void reload_all();

    void set_current(TreeNode* node);
    TreeNode* current() const { return current_; }
    void set_context_target(TreeNode* node);
    void set_drop_target(TreeNode* node);
    /// Folders still being read.
    int loading_count() const;

    /// Tests: called first in every folder's loading job (on its thread) with the folder; nullptr removes it.
    using FetchHook = std::function<void(const std::filesystem::path&)>;
    static void set_fetch_hook_for_tests(FetchHook hook);

private:
    TreeNode* make_folder(TreeNode::Kind kind, const std::filesystem::path& path, const std::string& label);
    void fetch(TreeNode* folder);
    void apply(TreeNode* folder, const std::vector<std::filesystem::path>& dirs);
    void changed(TreeNode* node, const QList<int>& roles);
    /// Brings `parent`'s children to `wanted` (by path) with minimal inserts and removals.
    void sync_children(TreeNode* parent, const std::vector<std::filesystem::path>& wanted,
                       const std::function<std::unique_ptr<TreeNode>(std::size_t)>& make,
                       const std::function<void(TreeNode&, std::size_t)>& update);
    bool on_path(const TreeNode* node) const;
    bool ejecting(const TreeNode* node) const;
    /// A subtree is about to leave: the marks must not point into it.
    void forget(const TreeNode* subtree);

    Services& services_;
    std::function<bool()> show_hidden_;
    std::unique_ptr<TreeNode> root_;
    TreeNode* quick_header_ = nullptr;
    TreeNode* volumes_header_ = nullptr;
    TreeNode* bookmarks_header_ = nullptr;
    /// Owns the Bookmarks header while it is out of the tree.
    std::unique_ptr<TreeNode> detached_bookmarks_;
    TreeNode* recent_header_ = nullptr;
    /// Puts a detached section header into the tree at `row`, or takes it out (keeping it in `detached`).
    void attach_section(std::unique_ptr<TreeNode>& detached, int row);
    void detach_section(std::unique_ptr<TreeNode>& detached, TreeNode* header);
    TreeNode* current_ = nullptr;
    TreeNode* context_ = nullptr;
    TreeNode* drop_ = nullptr;
};

}  // namespace fileem::ui
