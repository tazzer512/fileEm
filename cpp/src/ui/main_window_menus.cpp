// MainWindow's context menus: what is in them and what their commands do.
#include "ui/main_window.h"

#include <algorithm>

#include "core/os.h"
#include "core/theme.h"
#include "platform/clipboard.h"
#include "platform/shell.h"
#include "ui/context_menu.h"
#include "ui/dialogs.h"
#include "ui/mac_keys.h"
#include "ui/main_window_helpers.h"
#include "ui/mdi.h"

namespace fileem::ui {

namespace fs = std::filesystem;

// ---- context menus ----

menu::Environment MainWindow::menu_environment(bool bookmarked) const {
    menu::Environment env;
    env.can_paste = services_->clipboard.has_files();
    env.dual = dual_;
    env.trash = services_->trash && services_->trash->supported();
    env.file_manager = platform::Shell::file_manager_name();
    env.bookmarked = bookmarked;
    return env;
}

menu::Items MainWindow::file_menu_items(FileTab* t) {
    const std::vector<FileEntry> entries = t->selected_entries();
    if (entries.empty()) {
        const fs::path& dir = t->current_dir();
        menu::BackgroundState state;
        state.show_hidden = show_hidden_;
        const columns::Sort& sort = t->table()->sort();
        state.sort_id = sort.column ? columns::info(*sort.column).id : "";
        state.ascending = sort.ascending;
        state.view_id = t->view_id();
        return menu::background_menu(dir, state, menu_environment(!dir.empty() && bookmarks_->contains(dir)));
    }
    std::vector<menu::Target> selection;
    for (const FileEntry& e : entries) {
        selection.push_back({e.path(), e.is_directory()});
    }
    const bool dir_bookmarked = entries.size() == 1 && entries[0].is_directory() && bookmarks_->contains(entries[0].path());
    return menu::file_menu(selection, t->current_dir(), menu_environment(dir_bookmarked));
}

menu::Items MainWindow::tree_menu_items(const TreeNode* node) {
    if (node == nullptr) {
        return {};
    }
    if (node == left_->tree().tree_model().bookmarks_header() || node == right_->tree().tree_model().bookmarks_header()) {
        return menu::bookmarks_header_menu();
    }
    if (node == left_->tree().tree_model().recent_header() || node == right_->tree().tree_model().recent_header()) {
        return menu::recent_header_menu();
    }
    if (node->kind == TreeNode::Kind::Recent) {
        return menu::recent_file_menu();
    }
    if (node->path.empty()) {
        return {};
    }
    menu::TreeTarget target;
    target.path = node->path;
    target.kind = node->kind == TreeNode::Kind::Quick      ? menu::TreeKind::Quick
                  : node->kind == TreeNode::Kind::Volume   ? menu::TreeKind::Volume
                  : node->kind == TreeNode::Kind::Bookmark ? menu::TreeKind::Bookmark
                                                           : menu::TreeKind::Folder;
    target.ejectable = node->ejectable;
    target.ejecting = is_ejecting(node->path);
    if (target.kind == menu::TreeKind::Bookmark) {
        const auto& all = bookmarks_->items();
        const auto it = std::find_if(all.begin(), all.end(), [&](const Bookmark& b) { return b.path == node->path; });
        target.first_bookmark = it == all.begin();
        target.last_bookmark = it == all.end() || it + 1 == all.end();
    }
    return menu::tree_menu(target, menu_environment(bookmarks_->contains(node->path)));
}

QMenu* MainWindow::build_file_menu(FileTab* t) {
    const menu::Items items = file_menu_items(t);
    std::vector<fs::path> sel = t->selected_paths();
    const std::vector<FileEntry> entries = t->selected_entries();
    const bool single_dir = entries.size() == 1 && entries[0].is_directory();
    sel.clear();
    for (const FileEntry& e : entries) {
        sel.push_back(e.path());  // in list order, like the menu's own reading of the selection
    }
    QPointer<FileTab> tab(t);
    const fs::path dir = t->current_dir();
    return render_menu(this, items, [this, tab, sel, single_dir, dir](const std::string& id) {
        if (tab) {
            run_file_command(id, tab, sel, single_dir, dir);
        }
    });
}

QMenu* MainWindow::build_tree_menu(ExplorerSide* side, TreeNode* node) {
    const menu::Items items = tree_menu_items(node);
    if (items.empty()) {
        return nullptr;
    }
    QPointer<ExplorerSide> guard(side);
    const fs::path dir = node->path;
    const std::string label = node->label;
    const bool recent = node->kind == TreeNode::Kind::Recent || node == side->tree().tree_model().recent_header();
    return render_menu(this, items, [this, guard, dir, label, recent](const std::string& id) {
        if (recent) {
            run_recent_command(id, guard, dir);
        } else if (id == "eject") {
            eject(dir, label);
        } else if (guard) {
            run_tree_command(id, guard, dir);
        }
    });
}

bool MainWindow::run_common_command(const std::string& id, const std::vector<fs::path>& paths) {
    if (id == "cut" || id == "copy") {
        clipboard_put(paths, id == "cut");
    } else if (id == "duplicate") {
        duplicate(paths);
    } else if (id == "compress") {
        compress(paths);
    } else if (id == "rename") {
        if (paths.size() == 1) {
            rename(paths[0]);
        }
    } else if (id == "trash" || id == "delete") {
        delete_paths(paths, id == "delete");
    } else if (id == "copy-path") {
        copy_paths(paths);
    } else if (id == "properties") {
        show_properties(paths);
    } else {
        return false;
    }
    return true;
}

void MainWindow::run_file_command(const std::string& id, FileTab* t, const std::vector<fs::path>& sel, bool single_dir,
                                  const fs::path& dir) {
    if (ExplorerSide* side = side_of(t); side != nullptr) {
        set_active_side(side);  // the commands below act on the side the menu was opened in
    }
    if (sel.empty()) {  // the folder's own menu
        if (id == "paste") {
            paste_into(dir);
        } else if (id == "hidden") {
            toggle_hidden();
        } else if (id == "refresh") {
            refresh_active();
        } else if (id == "new-folder") {
            new_folder_in(dir);
        } else if (id == "new-file") {
            new_file_in(dir);
        } else if (id == "terminal") {
            open_terminal(dir);
        } else if (id == "run-command") {
            run_command(dir, {});
        } else if (id == "search") {
            search(dir);
        } else if (id == "open-folder") {
            services_->shell.open(dir, [this](const std::string& m) { dialogs::error(this, "Open", m); });
        } else if (id == "bookmark-add" || id == "bookmark-remove") {
            toggle_bookmark(dir);
        } else if (id == "copy-path" || id == "properties") {
            run_common_command(id, {dir});
        } else if (id.rfind("sort:", 0) == 0 || id == "sort-ascending" || id == "sort-descending") {
            t->run_sort_command(id);
        } else if (id.rfind("view:", 0) == 0) {
            t->set_view_id(id.substr(5));
        }
        return;
    }
    if (id == "open") {
        open_selection();
    } else if (id == "open-new-tab") {
        side_of(t)->new_tab(sel[0], true);
    } else if (id == "open-other-side") {
        open_in_other_side(sel[0]);
    } else if (id == "terminal") {
        open_terminal(single_dir ? sel[0] : dir);
    } else if (id == "run-command") {
        run_command(dir, sel);
    } else if (id == "reveal") {
        reveal(sel[0]);
    } else if (id == "search") {
        search(sel[0]);
    } else if (id == "paste-into") {
        paste_into(sel[0]);
    } else if (id == "paste") {
        paste_into(dir);
    } else if (id == "copy-other" || id == "move-other") {
        transfer_to_other(sel, id == "move-other");
    } else if (id == "extract-here" || id == "extract-folder") {
        extract(sel[0], id == "extract-folder");
    } else if (id == "bookmark-add" || id == "bookmark-remove") {
        toggle_bookmark(sel[0]);
    } else {
        run_common_command(id, sel);
    }
}

void MainWindow::run_tree_command(const std::string& id, ExplorerSide* side, const fs::path& dir) {
    set_active_side(side);
    if (id == "open") {
        side->active_tab()->navigate_to(dir);
    } else if (id == "open-new-tab") {
        side->new_tab(dir, true);
    } else if (id == "open-other-side") {
        open_in_other_side(dir);
    } else if (id == "terminal") {
        open_terminal(dir);
    } else if (id == "run-command") {
        run_command(dir, {});
    } else if (id == "reveal") {
        reveal(dir);
    } else if (id == "search") {
        search(dir);
    } else if (id == "paste-into") {
        paste_into(dir);
    } else if (id == "new-folder") {
        new_folder_in(dir);
    } else if (id == "new-file") {
        new_file_in(dir);
    } else if (id == "bookmark-add" || id == "bookmark-remove") {
        toggle_bookmark(dir);
    } else if (id == "bookmark-rename") {
        rename_bookmark(dir);
    } else if (id == "bookmark-up" || id == "bookmark-down") {
        bookmarks_->move(dir, id == "bookmark-up" ? -1 : 1);
    } else if (id == "bookmarks-manage") {
        manage_bookmarks();
    } else if (id == "extract-here" || id == "extract-folder") {
        extract(dir, id == "extract-folder");
    } else {
        run_common_command(id, {dir});
    }
}

}  // namespace fileem::ui
