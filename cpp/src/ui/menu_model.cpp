#include "ui/menu_model.h"

#include <algorithm>
#include <cctype>

#include "core/columns.h"
#include "core/fs_util.h"
#include "ops/archive_formats.h"

namespace fileem::ui::menu {

namespace {

Item action(std::string id, std::string label, std::string hint = {}) {
    Item i;
    i.icon = std::string(icon_for(id));
    i.id = std::move(id);
    i.label = std::move(label);
    i.hint = std::move(hint);
    return i;
}

Item disabled(Item i, bool off = true) {
    i.enabled = !off;
    return i;
}

Item submenu(std::string label, Items children, std::string icon = {}) {
    Item i;
    i.icon = std::move(icon);
    i.label = std::move(label);
    i.children = std::move(children);
    return i;
}

void separator(Items& out) {
    Item i;
    i.separator = true;
    out.push_back(std::move(i));
}

Item new_menu(const std::filesystem::path& dir) {
    Item m = submenu("New", {action("new-folder", "Folder", "F7"), action("new-file", "Text file")},
                     "mdi2p-plus-box-outline");
    m.enabled = !dir.empty();
    return m;
}

Item search_item() {
    return action("search", "Search in folder…", "Ctrl+Shift+F");
}

Item bookmark_toggle(const Environment& env) {
    return env.bookmarked ? action("bookmark-remove", "Remove from bookmarks")
                          : action("bookmark-add", "Add to bookmarks", "Ctrl+D");
}

Item view_menu(const std::string& view_id) {
    return submenu("View", view_items(view_id), "mdi2v-view-grid-outline");
}

}  // namespace

std::string_view icon_for(std::string_view id) {
    struct Pair {
        std::string_view id;
        std::string_view icon;
    };
    // MainWindow.fileMenuItems / folderBackgroundItems / treeMenuItems / SearchWindow's menu in the Java app
    static constexpr Pair kIcons[] = {
        {"open", "mdi2o-open-in-app"},
        {"recent-open", "mdi2o-open-in-app"},
        {"recent-show", "mdi2f-folder-open-outline"},
        {"recent-remove", "mdi2c-close"},
        {"recent-clear", "mdi2h-history"},
        {"open-new-tab", "mdi2t-tab-plus"},
        {"open-other-side", "mdi2v-view-split-vertical"},
        {"open-containing", "mdi2f-folder-open-outline"},
        {"terminal", "mdi2c-console"},
        {"run-command", "mdi2p-play"},
        {"search", "mdi2f-file-search-outline"},
        {"reveal", "mdi2f-folder-search-outline"},
        {"open-folder", "mdi2f-folder-search-outline"},
        {"cut", "mdi2c-content-cut"},
        {"copy", "mdi2c-content-copy"},
        {"paste", "mdi2c-content-paste"},
        {"paste-into", "mdi2c-content-paste"},
        {"copy-other", "mdi2f-file-move"},
        {"move-other", "mdi2f-file-move"},
        {"duplicate", "mdi2c-content-duplicate"},
        {"compress", "mdi2a-archive-arrow-down-outline"},
        {"extract-here", "mdi2a-archive-arrow-up-outline"},
        {"extract-folder", "mdi2f-folder-zip-outline"},
        {"rename", "mdi2r-rename-box"},
        {"trash", "mdi2d-delete"},
        {"delete", "mdi2d-delete-forever"},
        {"bookmark-add", "mdi2b-bookmark-plus"},
        {"bookmark-remove", "mdi2b-bookmark-remove"},
        {"bookmark-rename", "mdi2p-pencil"},
        {"bookmark-up", "mdi2a-arrow-up"},
        {"bookmark-down", "mdi2a-arrow-down"},
        {"bookmarks-manage", "mdi2b-bookmark-multiple"},
        {"copy-path", "mdi2c-clipboard-text-outline"},
        {"properties", "mdi2i-information-outline"},
        {"refresh", "mdi2r-refresh"},
        {"new-folder", "mdi2f-folder-plus"},
        {"new-file", "mdi2f-file-document-outline"},
        {"eject", "mdi2e-eject"},
    };
    for (const Pair& p : kIcons) {
        if (p.id == id) {
            return p.icon;
        }
    }
    return {};
}

bool is_archive(const std::filesystem::path& p) {
    return ops::archive_formats::extractable(p);
}

Items view_items(const std::string& view_id) {
    Items out;
    for (view::Mode m : view::kAll) {
        const view::Info& info = view::info(m);
        Item i = action(std::string("view:") + info.id, info.label, "Ctrl+Shift+" + std::to_string(view::index(m) + 1));
        i.icon = info.icon;
        i.checkable = true;
        i.checked = view_id == info.id;
        out.push_back(std::move(i));
    }
    return out;
}

Items sort_items(const std::string& sort_id, bool ascending) {
    Items out;
    for (columns::Column c : columns::kAll) {
        const columns::Info& info = columns::info(c);
        if (!info.sort) {
            continue;
        }
        Item i = action(std::string("sort:") + info.id, info.title);
        i.checkable = true;
        i.checked = sort_id == info.id;
        out.push_back(std::move(i));
    }
    separator(out);
    Item asc = action("sort-ascending", "Ascending");
    asc.checkable = true;
    asc.checked = ascending;
    Item desc = action("sort-descending", "Descending");
    desc.checkable = true;
    desc.checked = !ascending;
    out.push_back(std::move(asc));
    out.push_back(std::move(desc));
    return out;
}

Items file_menu(const std::vector<Target>& selection, const std::filesystem::path& current_dir, const Environment& env) {
    Items out;
    if (selection.empty()) {
        return out;
    }
    const Target& first = selection.front();
    const bool single = selection.size() == 1;
    const bool single_dir = single && first.directory;

    Item open = action("open", "Open");
    open.is_default = true;
    out.push_back(open);
    if (single_dir) {
        out.push_back(action("open-new-tab", "Open in new tab"));
        out.push_back(action("open-other-side", "Open in other side"));
    }
    out.push_back(action("terminal", "Open in terminal"));
    out.push_back(action("run-command", "Run command…"));  // C++ only: the selection as its arguments
    if (single_dir) {
        out.push_back(search_item());
    }
    if (single) {
        out.push_back(action("reveal", "Show in " + env.file_manager));
    }
    separator(out);
    out.push_back(action("cut", "Cut"));
    out.push_back(action("copy", "Copy"));
    // like Java: left out while nothing is on the clipboard (the empty-space and tree menus keep a disabled item)
    if (env.can_paste) {
        out.push_back(single_dir ? action("paste-into", "Paste into folder") : action("paste", "Paste"));
    }
    separator(out);
    out.push_back(disabled(action("copy-other", "Copy to other side…", "F5"), !env.dual));
    out.push_back(disabled(action("move-other", "Move to other side…", "F6"), !env.dual));
    out.push_back(action("duplicate", "Duplicate"));
    separator(out);
    out.push_back(action("compress", "Compress to ZIP"));
    if (single && !first.directory && is_archive(first.path)) {
        out.push_back(action("extract-here", "Extract here"));
        out.push_back(action("extract-folder", "Extract to folder"));
    }
    separator(out);
    out.push_back(disabled(action("rename", "Rename", "F2"), !single));
    if (env.trash) {
        out.push_back(action("trash", "Move to Trash", "Del"));
    }
    out.push_back(action("delete", "Delete permanently", "Shift+Del"));
    separator(out);
    if (single_dir) {
        out.push_back(bookmark_toggle(env));
    }
    out.push_back(action("copy-path", "Copy path"));
    out.push_back(action("properties", "Properties", "Alt+Enter"));
    (void)current_dir;
    return out;
}

Items search_result_menu(std::size_t selected, const Environment& env) {
    Items out;
    if (selected == 0) {
        return out;
    }
    Item open = action("open", "Open", "Enter");
    open.is_default = true;
    out.push_back(open);
    out.push_back(action("open-containing", "Open containing folder"));
    out.push_back(action("terminal", "Open in terminal"));  // C++ only: in the result's folder (a folder: in it)
    separator(out);
    out.push_back(action("cut", "Cut", "Ctrl+X"));
    out.push_back(action("copy", "Copy", "Ctrl+C"));
    separator(out);
    out.push_back(disabled(action("rename", "Rename", "F2"), selected != 1));
    if (env.trash) {
        out.push_back(action("trash", "Move to Trash", "Del"));
    }
    out.push_back(action("delete", "Delete permanently", "Shift+Del"));
    separator(out);
    out.push_back(action("copy-path", "Copy path"));
    out.push_back(action("properties", "Properties", "Alt+Enter"));
    return out;
}

Items background_menu(const std::filesystem::path& dir, const BackgroundState& state, const Environment& env) {
    Items out;
    out.push_back(disabled(action("paste", "Paste"), !env.can_paste));
    separator(out);
    out.push_back(view_menu(state.view_id));
    out.push_back(submenu("Sort by", sort_items(state.sort_id, state.ascending), "mdi2s-sort"));
    out.push_back(new_menu(dir));
    Item hidden = action("hidden", "Show hidden files");
    hidden.checkable = true;
    hidden.checked = state.show_hidden;
    out.push_back(hidden);
    out.push_back(action("refresh", "Refresh", "Ctrl+R"));
    separator(out);
    if (!dir.empty()) {
        out.push_back(search_item());
        out.push_back(action("terminal", "Open in terminal"));
        out.push_back(action("run-command", "Run command…"));  // C++ only
        out.push_back(action("open-folder", "Open in " + env.file_manager));
        separator(out);
        out.push_back(bookmark_toggle(env));
        out.push_back(action("copy-path", "Copy path"));
    }
    out.push_back(action("properties", "Properties", "Alt+Enter"));
    return out;
}

Items tree_menu(const TreeTarget& t, const Environment& env) {
    const bool plain_folder = t.kind == TreeKind::Folder;
    const bool volume = t.kind == TreeKind::Volume;
    Items out;
    Item open = action("open", "Open");
    open.icon = "mdi2f-folder-open-outline";  // Java's tree menu: a folder
    open.is_default = true;
    out.push_back(open);
    out.push_back(action("open-new-tab", "Open in new tab"));
    out.push_back(action("open-other-side", "Open in other side"));
    out.push_back(action("terminal", "Open in terminal"));
    out.push_back(action("run-command", "Run command…"));  // C++ only
    out.push_back(action("reveal", "Show in " + env.file_manager));
    out.push_back(search_item());
    separator(out);
    if (plain_folder) {
        out.push_back(action("cut", "Cut"));
    }
    if (!volume) {
        out.push_back(action("copy", "Copy"));
    }
    out.push_back(disabled(action("paste-into", "Paste into folder"), !env.can_paste));
    out.push_back(new_menu(t.path));
    separator(out);
    if (plain_folder) {
        out.push_back(action("duplicate", "Duplicate"));
    }
    if (!volume) {
        out.push_back(action("compress", "Compress to ZIP"));
    }
    if (plain_folder) {
        out.push_back(action("rename", "Rename…"));
        if (env.trash) {
            out.push_back(action("trash", "Move to Trash"));
        }
        out.push_back(action("delete", "Delete permanently"));
    }
    separator(out);
    if (t.kind == TreeKind::Bookmark) {
        out.push_back(action("bookmark-rename", "Rename bookmark…"));
        out.push_back(action("bookmark-remove", "Remove bookmark"));
        out.push_back(disabled(action("bookmark-up", "Move up"), t.first_bookmark));
        out.push_back(disabled(action("bookmark-down", "Move down"), t.last_bookmark));
        out.push_back(action("bookmarks-manage", "Manage bookmarks…", "Ctrl+Shift+B"));
    } else {
        out.push_back(bookmark_toggle(env));
    }
    separator(out);
    out.push_back(action("copy-path", "Copy path"));
    out.push_back(action("properties", "Properties"));
    if (volume && t.ejectable) {
        separator(out);
        out.push_back(disabled(action("eject", "Eject"), t.ejecting));
    }
    return out;
}

Items recent_header_menu() {
    return {action("recent-clear", "Clear recent files")};
}

Items recent_file_menu() {
    Items out;
    Item open = action("recent-open", "Open");
    open.is_default = true;
    out.push_back(open);
    out.push_back(action("recent-show", "Open containing folder"));
    out.push_back(action("terminal", "Open in terminal"));
    separator(out);
    out.push_back(action("recent-remove", "Remove from recent files"));
    out.push_back(action("recent-clear", "Clear recent files"));
    separator(out);
    out.push_back(action("copy-path", "Copy path"));
    out.push_back(action("properties", "Properties", "Alt+Enter"));
    return out;
}

Items bookmarks_header_menu() {
    return {action("bookmarks-manage", "Manage bookmarks…", "Ctrl+Shift+B")};
}

std::string plain(std::string_view label) {
    std::string s(label);
    for (const char* dots : {"…", "..."}) {
        const std::string d(dots);
        if (s.size() >= d.size() && s.compare(s.size() - d.size(), d.size(), d) == 0) {
            s.resize(s.size() - d.size());
            break;
        }
    }
    return s;
}

const Item* find(const Items& items, std::string_view label_path) {
    const auto gt = label_path.find(" > ");
    const std::string head = plain(label_path.substr(0, gt));
    for (const Item& i : items) {
        if (i.separator || plain(i.label) != head) {
            continue;
        }
        if (gt == std::string_view::npos) {
            return &i;
        }
        return find(i.children, label_path.substr(gt + 3));
    }
    return nullptr;
}

std::vector<std::string> labels(const Items& items) {
    std::vector<std::string> out;
    for (const Item& i : items) {
        if (!i.separator) {
            out.push_back(i.label);
        }
    }
    return out;
}

}  // namespace fileem::ui::menu
