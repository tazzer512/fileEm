#pragma once
// The context menus as plain data (port of MainWindow.fileMenuItems / treeMenuItems / the empty-space
// menu): which items a menu offers for a selection, a folder, a tree item. No toolkit here, so the rules
// (shortcuts never offer cut, rename, delete or duplicate; an archive (zip, 7z, rar) offers Extract ...) are unit-tested; the
// window renders the items into a QMenu when a menu is requested and maps an item's `id` to a command.

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "core/view_mode.h"

namespace fileem::ui::menu {

struct Item {
    /// What the item does ("open", "rename", "sort:size" ...); empty for separators and submenus.
    std::string id;
    /// The text, shown literally (file names never become mnemonics).
    std::string label;
    /// The shortcut shown at the right ("F2"), not part of the label.
    std::string hint;
    /// The Java app's icon of the item ("mdi2c-content-copy", drawn by ui/mdi); empty for none.
    std::string icon;
    bool separator = false;
    bool enabled = true;
    /// A check mark (or a radio dot for the Sort by choices) stands next to the label.
    bool checkable = false;
    bool checked = false;
    /// The item a double-click does (shown bold).
    bool is_default = false;
    /// Not empty: a submenu.
    std::vector<Item> children;

    bool is_submenu() const { return !children.empty(); }
};
using Items = std::vector<Item>;

/// One selected file or folder.
struct Target {
    std::filesystem::path path;
    bool directory = false;
};

/// What the menus depend on besides the target.
struct Environment {
    /// Files are on the clipboard.
    bool can_paste = false;
    /// The second side is shown (Copy / Move to other side).
    bool dual = false;
    /// The system has a Trash (otherwise only "Delete permanently" is offered).
    bool trash = true;
    /// "file manager" on Linux and macOS, "Explorer" on Windows.
    std::string file_manager = "file manager";
    /// The folder (or the single selected folder) is bookmarked.
    bool bookmarked = false;
};

/// The right-click menu of the file list for a non-empty selection.
Items file_menu(const std::vector<Target>& selection, const std::filesystem::path& current_dir, const Environment& env);

/// The right-click menu of the search window's results (the file list's commands, Open containing folder in place of
/// the folder ones); empty for no selection. Rename needs exactly one result.
Items search_result_menu(std::size_t selected, const Environment& env);

struct BackgroundState {
    bool show_hidden = false;
    /// The sort column's id ("name", "size", ...; empty: not sorted by a column) and direction.
    std::string sort_id;
    bool ascending = true;
    /// The view's id ("details" ...) for the View submenu.
    std::string view_id = "details";
};

/// The menu of the empty space in the list: the folder itself.
Items background_menu(const std::filesystem::path& dir, const BackgroundState& state, const Environment& env);

/// Explorer's eight views with the shortcut of each, the one with `view_id` checked (the View submenu, the view
/// button and the toolbar's View menu).
Items view_items(const std::string& view_id);

/// The Sort by choices of a list: the columns, then the direction (the submenu of the empty-space menu).
Items sort_items(const std::string& sort_id, bool ascending);

enum class TreeKind { Quick, Volume, Folder, Bookmark };

struct TreeTarget {
    TreeKind kind = TreeKind::Folder;
    std::filesystem::path path;
    bool ejectable = false;
    /// An eject of this drive is running.
    bool ejecting = false;
    /// Bookmark items: their place in the list.
    bool first_bookmark = false;
    bool last_bookmark = false;
};

/// The menu of a folder, bookmark or drive in the tree. Quick access, bookmarks and drives are shortcuts:
/// no cut, rename, delete or duplicate (drives not even Copy and Compress). Eject (removable drives only) is
/// disabled while that drive is being ejected.
Items tree_menu(const TreeTarget& target, const Environment& env);

/// The menu of the Bookmarks section's header: Manage bookmarks.
Items bookmarks_header_menu();
/// The tree's Recent files header (C++ only): Clear recent files.
Items recent_header_menu();
/// A recent file in the tree (C++ only): Open, Open containing folder, Open in terminal, Remove, Clear, Copy path,
/// Properties.
Items recent_file_menu();

/// The icon an item id has in the Java menus ("copy" -> "mdi2c-content-copy"); empty for none. The tree's Open is a
/// folder ("mdi2f-folder-open-outline"), every other Open "mdi2o-open-in-app".
std::string_view icon_for(std::string_view id);

/// Whether Extract handles the file: .zip, and (C++ only) .7z and .rar, any case.
bool is_archive(const std::filesystem::path& p);

/// The item with this label path ("Sort by > Size"), compared without the ellipsis and shortcut hint; null when none.
const Item* find(const Items& items, std::string_view label_path);
/// The labels of the items (separators left out).
std::vector<std::string> labels(const Items& items);
/// A label as people compare it: no trailing "…" or "...".
std::string plain(std::string_view label);

}  // namespace fileem::ui::menu
