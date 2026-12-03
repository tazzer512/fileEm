#include "ui/tree_model.h"

#include <QApplication>
#include <QFont>
#include <QStyle>
#include <algorithm>
#include <cstdint>
#include <map>
#include <mutex>
#include <unordered_map>

#include "core/file_types.h"
#include "core/formats.h"
#include "core/fs_util.h"
#include "core/listing.h"
#include "core/os.h"
#include "ui/mdi.h"
#include "ui/qt_text.h"

namespace fileem::ui {

namespace {
constexpr const char* kRecentHint = "Files you open appear here";
}

namespace fs = std::filesystem;

namespace {

struct PathHash {
    std::size_t operator()(const fs::path& p) const noexcept { return fs::hash_value(p); }
};

std::mutex g_hook_mutex;
TreeModel::FetchHook g_fetch_hook;

TreeModel::FetchHook fetch_hook() {
    const std::lock_guard lock(g_hook_mutex);
    return g_fetch_hook;
}

}  // namespace

void TreeModel::set_fetch_hook_for_tests(FetchHook hook) {
    const std::lock_guard lock(g_hook_mutex);
    g_fetch_hook = std::move(hook);
}

TreeNode::~TreeNode() {
    // Cancelled, not waited for (UI thread: a job reading a hung mount would freeze it). The jobs' work holds only
    // copies; their callbacks are dropped with the cancel, and a watch listener checks `alive`.
    fetch_job.cancel();
    watch_job.cancel();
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

namespace {
/// Java's FolderTree: a USB stick, a network share or a disk.
std::string volume_icon(platform::VolumeKind kind) {
    switch (kind) {
        case platform::VolumeKind::Removable:
            return "mdi2u-usb-flash-drive";
        case platform::VolumeKind::Network:
            return "mdi2s-server-network";
        default:
            return "mdi2h-harddisk";
    }
}
}  // namespace

TreeModel::TreeModel(Services& services, std::function<bool()> show_hidden, QObject* parent)
    : QAbstractItemModel(parent), services_(services), show_hidden_(std::move(show_hidden)) {
    root_ = std::make_unique<TreeNode>(TreeNode::Kind::Header, fs::path(), "");
    auto quick = std::make_unique<TreeNode>(TreeNode::Kind::Header, fs::path(), "Quick access");
    auto volumes = std::make_unique<TreeNode>(TreeNode::Kind::Header, fs::path(),
                                              platform::volumes::section_title(os::is_windows()));
    // C++ only: Recent files, always first (filled by set_recent; a hint row while empty)
    auto recent = std::make_unique<TreeNode>(TreeNode::Kind::Header, fs::path(), "Recent files");
    recent->icon = "mdi2h-history";
    recent_header_ = recent.get();
    recent->parent = root_.get();
    root_->children.push_back(std::move(recent));
    recent_header_->children.push_back(std::make_unique<TreeNode>(TreeNode::Kind::Note, fs::path(), kRecentHint));
    recent_header_->children.back()->parent = recent_header_;
    quick->icon = "mdi2s-star";
    volumes->icon = "mdi2l-laptop";
    quick_header_ = quick.get();
    volumes_header_ = volumes.get();
    quick->parent = root_.get();
    volumes->parent = root_.get();
    root_->children.push_back(std::move(quick));
    root_->children.push_back(std::move(volumes));
    detached_bookmarks_ = std::make_unique<TreeNode>(TreeNode::Kind::Header, fs::path(), "Bookmarks");
    detached_bookmarks_->icon = "mdi2b-bookmark-multiple";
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
    if (!index.isValid() || !(n->is_folder() || n->kind == TreeNode::Kind::Recent)) {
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
        case Qt::ForegroundRole:
            if (n->kind == TreeNode::Kind::Note) {
                return mdi::color("muted");  // a hint, not an item
            }
            return {};
        case Qt::DecorationRole:
            // Java's TreeNode icons and colour classes
            switch (n->kind) {
                case TreeNode::Kind::Header:
                    return n->icon.empty() ? QVariant() : QVariant(mdi::icon_named(n->icon, "icon-header"));
                case TreeNode::Kind::Quick:
                    return mdi::icon_named(n->icon, "icon-quick");
                case TreeNode::Kind::Volume:
                    return mdi::icon_named(n->icon, "icon-volume");
                case TreeNode::Kind::Folder:
                    return mdi::for_category(file_types::Category::Folder);
                case TreeNode::Kind::Bookmark:
                    return mdi::icon("mdi2b-bookmark", "icon-bookmark");
                case TreeNode::Kind::Recent: {
                    const std::string name = fs_util::to_utf8(n->path.filename());
                    return mdi::for_category(file_types::category(file_types::extension(name, false), false));
                }
                default:
                    return {};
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
    // Hash lookups and one model signal per run of rows: a folder with 20000 subfolders syncs in
    // linear time instead of comparing every child with every wanted path.
    constexpr std::size_t kNone = static_cast<std::size_t>(-1);
    const QModelIndex pi = index_of(parent);
    auto& children = parent->children;

    // where each wanted path goes; a path wanted twice (never for a listing) chains its later places
    std::unordered_map<fs::path, std::size_t, PathHash> first;
    first.reserve(wanted.size());
    std::vector<std::size_t> next(wanted.size(), kNone);
    for (std::size_t j = wanted.size(); j-- > 0;) {
        const auto [it, inserted] = first.try_emplace(wanted[j], j);
        if (!inserted) {
            next[j] = it->second;
            it->second = j;
        }
    }

    // 1. each child claims its place. What is no longer wanted goes; a child out of order (never for sorted lists)
    // is taken out and put back at its place, keeping its node. "Loading..." rows at the end stay until the real rows
    // are in (a branch without rows would fold), others go.
    enum class Fate : std::uint8_t { Stays, Goes, Moves };
    std::vector<Fate> fate(children.size(), Fate::Goes);
    std::vector<std::size_t> place(children.size(), kNone);
    std::vector<char> in_place(wanted.size(), 0);
    std::size_t tail = children.size();  // the trailing "Loading..." rows start here
    while (tail > 0 && children[tail - 1]->kind == TreeNode::Kind::Loading) {
        --tail;
    }
    std::size_t last = 0;
    bool any = false;
    for (std::size_t r = 0; r < children.size(); ++r) {
        TreeNode* c = children[r].get();
        if (c->kind == TreeNode::Kind::Loading) {
            fate[r] = r >= tail ? Fate::Stays : Fate::Goes;
            continue;
        }
        const auto it = first.find(c->path);
        if (it == first.end()) {
            continue;  // goes
        }
        const std::size_t j = it->second;
        if (next[j] == kNone) {
            first.erase(it);
        } else {
            it->second = next[j];
        }
        place[r] = j;
        if (any && j < last) {
            fate[r] = Fate::Moves;
        } else {
            fate[r] = Fate::Stays;
            in_place[j] = 1;
            last = j;
            any = true;
        }
    }
    // runs of leaving rows, from the end so the earlier row numbers stay right
    std::vector<std::unique_ptr<TreeNode>> moved(wanted.size());
    for (std::size_t r = children.size(); r-- > 0;) {
        if (fate[r] == Fate::Stays) {
            continue;
        }
        std::size_t a = r;
        while (a > 0 && fate[a - 1] != Fate::Stays) {
            --a;
        }
        for (std::size_t k = a; k <= r; ++k) {
            if (fate[k] == Fate::Goes) {
                forget(children[k].get());
            }
        }
        beginRemoveRows(pi, static_cast<int>(a), static_cast<int>(r));
        for (std::size_t k = a; k <= r; ++k) {
            if (fate[k] == Fate::Moves) {
                moved[place[k]] = std::move(children[k]);
            }
        }
        children.erase(children.begin() + static_cast<std::ptrdiff_t>(a),
                       children.begin() + static_cast<std::ptrdiff_t>(r) + 1);
        endRemoveRows();
        r = a;
    }

    // 2. the rest comes in at its place, a run of rows at a time; what stays keeps its node (expansion, selection,
    // watch)
    for (std::size_t i = 0; i < wanted.size();) {
        if (in_place[i] != 0) {
            update(*children[i], i);
            ++i;
            continue;
        }
        std::size_t k = i;
        std::vector<std::unique_ptr<TreeNode>> run;
        std::vector<std::size_t> reused;
        while (k < wanted.size() && in_place[k] == 0) {
            std::unique_ptr<TreeNode> n;
            if (moved[k]) {
                n = std::move(moved[k]);
                reused.push_back(k);
            } else {
                n = make(k);
            }
            n->parent = parent;
            run.push_back(std::move(n));
            ++k;
        }
        beginInsertRows(pi, static_cast<int>(i), static_cast<int>(k) - 1);
        children.insert(children.begin() + static_cast<std::ptrdiff_t>(i), std::make_move_iterator(run.begin()),
                        std::make_move_iterator(run.end()));
        endInsertRows();
        for (const std::size_t m : reused) {
            update(*children[m], m);  // a node put back keeps its state; its label may have changed
        }
        i = k;
    }
    // 3. the placeholders, now behind the real rows, leave
    if (children.size() > wanted.size()) {
        beginRemoveRows(pi, static_cast<int>(wanted.size()), static_cast<int>(children.size()) - 1);
        children.erase(children.begin() + static_cast<std::ptrdiff_t>(wanted.size()), children.end());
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
            n->icon = places[i].icon;
            return std::unique_ptr<TreeNode>(n);
        },
        [&](TreeNode& n, std::size_t i) {
            if (n.label != places[i].label || n.icon != places[i].icon) {
                n.label = places[i].label;
                n.icon = places[i].icon;
                changed(&n, {Qt::DisplayRole, Qt::DecorationRole});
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
            n->icon = volume_icon(volumes[i].kind);
            return std::unique_ptr<TreeNode>(n);
        },
        [&](TreeNode& n, std::size_t i) {
            const std::string extra = extra_of(volumes[i]);
            const std::string icon = volume_icon(volumes[i].kind);
            if (n.label != volumes[i].label || n.extra != extra || n.ejectable != volumes[i].ejectable ||
                n.icon != icon) {
                n.label = volumes[i].label;
                n.extra = extra;
                n.ejectable = volumes[i].ejectable;
                n.icon = icon;
                changed(&n, {Qt::DisplayRole, ExtraRole, EjectableRole, Qt::DecorationRole});
            }
        });
}

void TreeModel::set_bookmarks(const std::vector<std::pair<fs::path, std::string>>& bookmarks) {
    std::vector<fs::path> wanted;
    for (const auto& b : bookmarks) {
        wanted.push_back(b.first);
    }
    if (!wanted.empty() && !bookmarks_shown()) {  // in first (empty), so the rows below arrive as model inserts
        attach_section(detached_bookmarks_, quick_header_->row() + 1);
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
        detach_section(detached_bookmarks_, bookmarks_header_);
    }
}

void TreeModel::attach_section(std::unique_ptr<TreeNode>& detached, int row) {
    beginInsertRows({}, row, row);
    detached->parent = root_.get();
    root_->children.insert(root_->children.begin() + row, std::move(detached));
    endInsertRows();
}

void TreeModel::detach_section(std::unique_ptr<TreeNode>& detached, TreeNode* header) {
    const int row = header->row();
    forget(header);
    beginRemoveRows({}, row, row);
    detached = std::move(root_->children[static_cast<std::size_t>(row)]);
    root_->children.erase(root_->children.begin() + row);
    detached->parent = nullptr;
    endRemoveRows();
}

void TreeModel::set_recent(const std::vector<fs::path>& files) {
    auto& rows = recent_header_->children;
    const bool hint = rows.size() == 1 && rows[0]->kind == TreeNode::Kind::Note;
    const QModelIndex header = index_of(recent_header_);
    if (hint && files.empty()) {
        return;  // the hint stays
    }
    if (hint && !files.empty()) {  // the hint goes before the files come
        beginRemoveRows(header, 0, 0);
        rows.clear();
        endRemoveRows();
    }
    sync_children(
        recent_header_, files,
        [&](std::size_t i) {
            return std::make_unique<TreeNode>(TreeNode::Kind::Recent, files[i], fs_util::to_utf8(files[i].filename()));
        },
        [](TreeNode&, std::size_t) {});
    if (files.empty() && rows.empty()) {
        beginInsertRows(header, 0, 0);
        rows.push_back(std::make_unique<TreeNode>(TreeNode::Kind::Note, fs::path(), kRecentHint));
        rows.back()->parent = recent_header_;
        endInsertRows();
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
            if (const auto hook = fetch_hook()) {
                hook(dir);
            }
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
    // the listener runs on the UI thread, but may be registered after the node is gone (its job is not waited for)
    const std::weak_ptr<void> alive = folder->alive;
    folder->watch_job =
        services_.jobs.io([watcher, dir, this, folder, alive](std::stop_token) {
                              return watcher.watch(dir, [this, folder, alive] {
                                  if (!alive.expired()) {
                                      reload(folder);
                                  }
                              });
                          },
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
