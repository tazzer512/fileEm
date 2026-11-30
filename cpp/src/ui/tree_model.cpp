#include "ui/tree_model.h"

#include <QApplication>
#include <QFont>
#include <QStyle>
#include <algorithm>
#include <map>

#include "core/formats.h"
#include "core/fs_util.h"
#include "core/listing.h"
#include "core/os.h"
#include "ui/qt_text.h"

namespace fileem::ui {

namespace fs = std::filesystem;

namespace {

void stop_job(JobHandle& job) {
    job.cancel();
    job.wait(std::chrono::seconds(2));  // a job that reads a hung mount can't be stopped: don't wait for it forever
}

}  // namespace

TreeNode::~TreeNode() {
    stop_job(fetch_job);
    stop_job(watch_job);
}

int TreeNode::row() const {
    if (parent == nullptr) {
        return 0;
    }
    for (std::size_t i = 0; i < parent->children.size(); ++i) {
        if (parent->children[i].get() == this) {
            return static_cast<int>(i);
        }
    }
    return 0;
}

TreeModel::TreeModel(Services& services, std::function<bool()> show_hidden, QObject* parent)
    : QAbstractItemModel(parent), services_(services), show_hidden_(std::move(show_hidden)) {
    root_ = std::make_unique<TreeNode>(TreeNode::Kind::Header, fs::path(), "");
    auto quick = std::make_unique<TreeNode>(TreeNode::Kind::Header, fs::path(), "Quick access");
    auto volumes = std::make_unique<TreeNode>(TreeNode::Kind::Header, fs::path(),
                                              platform::volumes::section_title(os::is_windows()));
    quick_header_ = quick.get();
    volumes_header_ = volumes.get();
    quick->parent = root_.get();
    volumes->parent = root_.get();
    root_->children.push_back(std::move(quick));
    root_->children.push_back(std::move(volumes));
    detached_bookmarks_ = std::make_unique<TreeNode>(TreeNode::Kind::Header, fs::path(), "Bookmarks");
    bookmarks_header_ = detached_bookmarks_.get();
    set_quick_access({places::home_place(os::home())});
}

TreeModel::~TreeModel() = default;

TreeNode* TreeModel::node(const QModelIndex& index) const {
    return index.isValid() ? static_cast<TreeNode*>(index.internalPointer()) : root_.get();
}

QModelIndex TreeModel::index_of(const TreeNode* n) const {
    if (n == nullptr || n == root_.get()) {
        return {};
    }
    return createIndex(n->row(), 0, const_cast<TreeNode*>(n));
}

QModelIndex TreeModel::index(int row, int column, const QModelIndex& parent) const {
    const TreeNode* p = node(parent);
    if (column != 0 || row < 0 || static_cast<std::size_t>(row) >= p->children.size()) {
        return {};
    }
    return createIndex(row, column, p->children[static_cast<std::size_t>(row)].get());
}

QModelIndex TreeModel::parent(const QModelIndex& child) const {
    if (!child.isValid()) {
        return {};
    }
    const TreeNode* p = node(child)->parent;
    return p == nullptr || p == root_.get() ? QModelIndex() : index_of(p);
}

int TreeModel::rowCount(const QModelIndex& parent) const {
    return static_cast<int>(node(parent)->children.size());
}

int TreeModel::columnCount(const QModelIndex&) const {
    return 1;
}

bool TreeModel::hasChildren(const QModelIndex& parent) const {
    return !node(parent)->children.empty();
}

Qt::ItemFlags TreeModel::flags(const QModelIndex& index) const {
    const TreeNode* n = node(index);
    if (!index.isValid() || !n->is_folder()) {
        return Qt::ItemIsEnabled;  // headers and "Loading..." rows can't be selected
    }
    return Qt::ItemIsEnabled | Qt::ItemIsSelectable;
}

void TreeModel::forget(const TreeNode* subtree) {
    for (const TreeNode* t = current_; t != nullptr; t = t->parent) {
        if (t == subtree) {
            current_ = nullptr;
            break;
        }
    }
    for (const TreeNode* t = context_; t != nullptr; t = t->parent) {
        if (t == subtree) {
            context_ = nullptr;
            break;
        }
    }
    for (const TreeNode* t = drop_; t != nullptr; t = t->parent) {
        if (t == subtree) {
            drop_ = nullptr;
            break;
        }
    }
}

bool TreeModel::on_path(const TreeNode* n) const {
    for (const TreeNode* t = current_; t != nullptr; t = t->parent) {
        if (t == n) {
            return true;
        }
    }
    return false;
}

QVariant TreeModel::data(const QModelIndex& index, int role) const {
    if (!index.isValid()) {
        return {};
    }
    const TreeNode* n = node(index);
    switch (role) {
        case Qt::DisplayRole:
            return n->kind == TreeNode::Kind::Loading ? QStringLiteral("Loading…") : qstr(n->label);
        case Qt::DecorationRole: {
            QStyle* style = QApplication::style();
            switch (n->kind) {
                case TreeNode::Kind::Quick:
                    return style->standardIcon(n->parent == quick_header_ && n->row() == 0 ? QStyle::SP_DirHomeIcon
                                                                                           : QStyle::SP_DirIcon);
                case TreeNode::Kind::Volume:
                    return style->standardIcon(QStyle::SP_DriveHDIcon);
                case TreeNode::Kind::Folder:
                    return style->standardIcon(QStyle::SP_DirIcon);
                case TreeNode::Kind::Bookmark:
                    return style->standardIcon(QStyle::SP_DirLinkIcon);
                default:
                    return {};
            }
        }
        case Qt::FontRole: {
            QFont f = QApplication::font();
            if (n->kind == TreeNode::Kind::Header || (n->is_folder() && on_path(n))) {
                f.setBold(true);
                return f;
            }
            return {};
        }
        case Qt::ToolTipRole:
            return n->path.empty() ? QVariant() : QVariant(plain_tooltip(qstr(fs_util::to_utf8(n->path))));
        case NodePathRole:
            return n->path.empty() ? QString() : qstr(fs_util::to_utf8(n->path));
        case ExtraRole:
            return n->kind == TreeNode::Kind::Volume && ejecting(n) ? QStringLiteral("Ejecting…") : qstr(n->extra);
        case EjectingRole:
            return n->kind == TreeNode::Kind::Volume && ejecting(n);
        case KindRole:
            return static_cast<int>(n->kind);
        case CurrentRole:
            return n->is_folder() && n == current_;
        case OnPathRole:
            return n->is_folder() && on_path(n);
        case ContextRole:
            return n == context_;
        case DropRole:
            return n == drop_;
        case EjectableRole:
            return n->ejectable;
        default:
            return {};
    }
}

bool TreeModel::ejecting(const TreeNode* n) const {
    return services_.on_ejecting_drive && services_.on_ejecting_drive(n->path);
}

void TreeModel::changed(TreeNode* n, const QList<int>& roles) {
    const QModelIndex i = index_of(n);
    if (i.isValid()) {
        emit dataChanged(i, i, roles);
    }
}

int TreeModel::loading_count() const {
    int count = 0;
    for_each(root_.get(), [&](TreeNode& n) { count += n.loading ? 1 : 0; });
    return count;
}

void TreeModel::for_each(TreeNode* from, const std::function<void(TreeNode&)>& visit) const {
    visit(*from);
    for (const auto& c : from->children) {
        for_each(c.get(), visit);
    }
}

TreeNode* TreeModel::find(const fs::path& dir) const {
    TreeNode* found = nullptr;
    TreeNode* in_bookmarks = nullptr;
    for_each(root_.get(), [&](TreeNode& n) {
        if (n.is_folder() && n.path == dir) {
            TreeNode*& slot = is_in_bookmarks(&n) ? in_bookmarks : found;
            slot = slot == nullptr ? &n : slot;
        }
    });
    return found != nullptr ? found : in_bookmarks;
}

bool TreeModel::is_in_bookmarks(const TreeNode* n) const {
    for (const TreeNode* t = n; t != nullptr; t = t->parent) {
        if (t == bookmarks_header_) {
            return true;
        }
    }
    return false;
}

TreeNode* TreeModel::make_folder(TreeNode::Kind kind, const fs::path& path, const std::string& label) {
    auto* folder = new TreeNode(kind, path, label);
    auto loading = std::make_unique<TreeNode>(TreeNode::Kind::Loading, fs::path(), "Loading…");
    loading->parent = folder;
    folder->children.push_back(std::move(loading));
    return folder;
}

// ---- children ----

void TreeModel::sync_children(TreeNode* parent, const std::vector<fs::path>& wanted,
                              const std::function<std::unique_ptr<TreeNode>(std::size_t)>& make,
                              const std::function<void(TreeNode&, std::size_t)>& update) {
    const QModelIndex pi = index_of(parent);
    // 1. what is no longer wanted goes (the "Loading..." row stays until the end)
    for (std::size_t i = parent->children.size(); i-- > 0;) {
        TreeNode* c = parent->children[i].get();
        if (c->kind == TreeNode::Kind::Loading) {
            continue;
        }
        if (std::find(wanted.begin(), wanted.end(), c->path) == wanted.end()) {
            forget(c);
            beginRemoveRows(pi, static_cast<int>(i), static_cast<int>(i));
            parent->children.erase(parent->children.begin() + static_cast<std::ptrdiff_t>(i));
            endRemoveRows();
        }
    }
    // 2. what is new comes in at its place; what stays keeps its node (expansion, selection, watch)
    for (std::size_t i = 0; i < wanted.size(); ++i) {
        if (i < parent->children.size() && parent->children[i]->path == wanted[i] &&
            parent->children[i]->kind != TreeNode::Kind::Loading) {
            update(*parent->children[i], i);
            continue;
        }
        std::size_t later = i + 1;
        while (later < parent->children.size() && parent->children[later]->path != wanted[i]) {
            ++later;
        }
        if (later < parent->children.size() && parent->children[later]->kind != TreeNode::Kind::Loading) {
            // out of order (never for sorted lists): move it by taking it out and putting it back
            beginRemoveRows(pi, static_cast<int>(later), static_cast<int>(later));
            auto moved = std::move(parent->children[later]);
            parent->children.erase(parent->children.begin() + static_cast<std::ptrdiff_t>(later));
            endRemoveRows();
            beginInsertRows(pi, static_cast<int>(i), static_cast<int>(i));
            parent->children.insert(parent->children.begin() + static_cast<std::ptrdiff_t>(i), std::move(moved));
            endInsertRows();
            update(*parent->children[i], i);
            continue;
        }
        auto fresh = make(i);
        fresh->parent = parent;
        beginInsertRows(pi, static_cast<int>(i), static_cast<int>(i));
        parent->children.insert(parent->children.begin() + static_cast<std::ptrdiff_t>(i), std::move(fresh));
        endInsertRows();
    }
    // 3. the placeholder, now behind the real rows, leaves
    for (std::size_t i = parent->children.size(); i-- > wanted.size();) {
        beginRemoveRows(pi, static_cast<int>(i), static_cast<int>(i));
        parent->children.erase(parent->children.begin() + static_cast<std::ptrdiff_t>(i));
        endRemoveRows();
    }
}

void TreeModel::set_quick_access(const std::vector<places::Place>& places) {
    std::vector<fs::path> wanted;
    for (const auto& p : places) {
        wanted.push_back(p.path);
    }
    sync_children(
        quick_header_, wanted,
        [&](std::size_t i) {
            TreeNode* n = make_folder(TreeNode::Kind::Quick, places[i].path, places[i].label);
            return std::unique_ptr<TreeNode>(n);
        },
        [&](TreeNode& n, std::size_t i) {
            if (n.label != places[i].label) {
                n.label = places[i].label;
                changed(&n, {Qt::DisplayRole});
            }
        });
}

void TreeModel::set_volumes(const std::vector<platform::Volume>& volumes) {
    std::vector<fs::path> wanted;
    for (const auto& v : volumes) {
        wanted.push_back(v.root);
    }
    const auto extra_of = [&](const platform::Volume& v) {
        return v.free >= 0 && v.total > 0 ? formats::size(v.free) + " free of " + formats::size(v.total)
                                          : std::string();
    };
    sync_children(
        volumes_header_, wanted,
        [&](std::size_t i) {
            TreeNode* n = make_folder(TreeNode::Kind::Volume, volumes[i].root, volumes[i].label);
            n->extra = extra_of(volumes[i]);
            n->ejectable = volumes[i].ejectable;
            return std::unique_ptr<TreeNode>(n);
        },
        [&](TreeNode& n, std::size_t i) {
            const std::string extra = extra_of(volumes[i]);
            if (n.label != volumes[i].label || n.extra != extra || n.ejectable != volumes[i].ejectable) {
                n.label = volumes[i].label;
                n.extra = extra;
                n.ejectable = volumes[i].ejectable;
                changed(&n, {Qt::DisplayRole, ExtraRole, EjectableRole});
            }
        });
}

void TreeModel::set_bookmarks(const std::vector<std::pair<fs::path, std::string>>& bookmarks) {
    std::vector<fs::path> wanted;
    for (const auto& b : bookmarks) {
        wanted.push_back(b.first);
    }
    if (!wanted.empty() && !bookmarks_shown()) {  // in first (empty), so the rows below arrive as model inserts
        beginInsertRows({}, 1, 1);
        detached_bookmarks_->parent = root_.get();
        root_->children.insert(root_->children.begin() + 1, std::move(detached_bookmarks_));
        endInsertRows();
    }
    if (bookmarks_shown()) {
        sync_children(
            bookmarks_header_, wanted,
            [&](std::size_t i) {
                TreeNode* n = make_folder(TreeNode::Kind::Bookmark, bookmarks[i].first, bookmarks[i].second);
                return std::unique_ptr<TreeNode>(n);
            },
            [&](TreeNode& n, std::size_t i) {
                if (n.label != bookmarks[i].second) {
                    n.label = bookmarks[i].second;
                    changed(&n, {Qt::DisplayRole});
                }
            });
    }
    if (wanted.empty() && bookmarks_shown()) {  // out last, once its rows went as model removals
        const int row = bookmarks_header_->row();
        forget(bookmarks_header_);
        beginRemoveRows({}, row, row);
        detached_bookmarks_ = std::move(root_->children[static_cast<std::size_t>(row)]);
        root_->children.erase(root_->children.begin() + row);
        detached_bookmarks_->parent = nullptr;
        endRemoveRows();
    }
}

void TreeModel::ejecting_changed() {
    for (const auto& v : volumes_header_->children) {
        changed(v.get(), {ExtraRole, EjectingRole});
    }
    std::vector<TreeNode*> folders;
    for_each(root_.get(), [&](TreeNode& n) {
        if (n.is_folder()) {
            folders.push_back(&n);
        }
    });
    for (TreeNode* n : folders) {
        update_watch(n);
    }
}

std::vector<fs::path> TreeModel::watched_paths() const {
    std::vector<fs::path> out;
    for_each(root_.get(), [&](TreeNode& n) {
        if (n.watched) {
            out.push_back(n.path);
        }
    });
    return out;
}

// ---- lazy loading ----

void TreeModel::load(TreeNode* folder, std::function<void()> then) {
    if (folder->loaded) {
        if (then) {
            then();
        }
        return;
    }
    if (then) {
        folder->waiting.push_back(std::move(then));
    }
    if (!folder->loading) {
        fetch(folder);
    }
}

void TreeModel::reload(TreeNode* folder) {
    if (folder->loading) {
        folder->reload_pending = folder->loaded;
    } else if (folder->loaded) {
        fetch(folder);
    }
}

void TreeModel::reload_all() {
    std::vector<TreeNode*> loaded;
    for_each(root_.get(), [&](TreeNode& n) {
        if (n.is_folder() && n.loaded) {
            loaded.push_back(&n);
        }
    });
    for (TreeNode* n : loaded) {
        reload(n);
    }
}

void TreeModel::fetch(TreeNode* folder) {
    folder->loading = true;
    const fs::path dir = folder->path;
    const bool hidden = show_hidden_();
    folder->fetch_job = services_.jobs.io(
        [dir, hidden](std::stop_token stop) {
            listing::Result r = listing::subfolders(dir, hidden, stop);
            check_cancelled(stop);
            std::vector<fs::path> out;
            out.reserve(r.entries.size());
            for (const FileEntry& e : r.entries) {
                out.push_back(e.path());
            }
            return out;  // a folder that can't be read has no subfolders to show
        },
        [this, folder](std::vector<fs::path> dirs) { apply(folder, dirs); },
        [this, folder](const std::string&) { apply(folder, {}); });
}

void TreeModel::apply(TreeNode* folder, const std::vector<fs::path>& dirs) {
    folder->loading = false;
    folder->loaded = true;
    sync_children(
        folder, dirs,
        [&](std::size_t i) {
            TreeNode* n = make_folder(TreeNode::Kind::Folder, dirs[i], fs_util::display_name(dirs[i]));
            return std::unique_ptr<TreeNode>(n);
        },
        [](TreeNode&, std::size_t) {});
    if (dirs.empty()) {
        changed(folder, {Qt::DisplayRole});  // no longer has children: the disclosure arrow goes
    }
    auto callbacks = std::move(folder->waiting);
    folder->waiting.clear();
    for (auto& cb : callbacks) {
        cb();
    }
    if (folder->reload_pending) {
        folder->reload_pending = false;
        fetch(folder);
    }
    update_watch(folder);
}

void TreeModel::update_watch(TreeNode* folder) {
    // not on a drive being ejected: a watch can keep it busy (Windows holds the folder open)
    const bool want = services_.watching && folder->loaded && folder->expanded && !ejecting(folder);
    if (want == folder->watched) {
        return;
    }
    if (!want) {
        folder->watched = false;
        folder->watch_job.cancel();
        folder->watch.close();
        return;
    }
    folder->watched = true;
    const fs::path dir = folder->path;
    // a registrar, not the watcher: at exit the watcher is destroyed before the jobs end
    const platform::WatchRegistrar watcher = services_.watcher.registrar();
    folder->watch_job =
        services_.jobs.io([watcher, dir, this,
                           folder](std::stop_token) { return watcher.watch(dir, [this, folder] { reload(folder); }); },
                          [this, folder](platform::WatchHandle handle) {
                              if (folder->watched && !folder->watch.active()) {
                                  folder->watch = std::move(handle);
                                  reload(folder);  // what changed while it was being registered
                              } else {
                                  handle.close();  // collapsed or removed meanwhile
                              }
                          });
}

// ---- marks ----

void TreeModel::set_current(TreeNode* n) {
    if (n == current_) {
        return;
    }
    TreeNode* old = current_;
    current_ = n;
    const QList<int> roles{CurrentRole, OnPathRole, Qt::FontRole};
    for (TreeNode* t = old; t != nullptr; t = t->parent) {
        changed(t, roles);
    }
    for (TreeNode* t = n; t != nullptr; t = t->parent) {
        changed(t, roles);
    }
}

void TreeModel::set_context_target(TreeNode* n) {
    TreeNode* old = context_;
    context_ = n;
    if (old != nullptr) {
        changed(old, {ContextRole});
    }
    if (n != nullptr) {
        changed(n, {ContextRole});
    }
}

void TreeModel::set_drop_target(TreeNode* n) {
    TreeNode* old = drop_;
    if (old == n) {
        return;
    }
    drop_ = n;
    if (old != nullptr) {
        changed(old, {DropRole});
    }
    if (n != nullptr) {
        changed(n, {DropRole});
    }
}

}  // namespace fileem::ui
