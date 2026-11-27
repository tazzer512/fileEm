#pragma once
// The C++ counterpart of the Java tests' package-private hooks: step definitions talk to the app
// only through this class (it may know widgets). It starts the real main window, sends input the
// way a user does (keys through the window system, so the application's key filter sees them),
// reads what the widgets show, and owns the fakes the scenarios need (listing gates, ...).
// Waiting pumps the event loop and never sleeps for a fixed time.

#include <QDialog>
#include <QEvent>
#include <QPoint>
#include <QMenu>
#include <QWidget>
#include <chrono>
#include <condition_variable>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "core/columns.h"
#include "core/session.h"

namespace fileem::ops::trash {
class Backend;
}

namespace fileem::ui {
class MainWindow;
class FileGrid;
class FileTab;
class FileTable;
class FolderTree;
struct TreeNode;
}  // namespace fileem::ui

namespace fileem::bdd {

/// Holds the first listing of a folder in its job (after it was read) until released or cancelled.
struct ListingGate {
    std::filesystem::path dir;
    std::mutex mutex;
    std::condition_variable_any cv;
    bool armed = true;
    bool reached = false;
    bool released = false;
    bool cancelled = false;

    void release();
    bool is_reached();
    bool was_cancelled();
};

class Driver {
public:
    Driver();
    ~Driver();
    Driver(const Driver&) = delete;
    Driver& operator=(const Driver&) = delete;

    // ---- lifecycle ----
    /// Shows the main window with the session of FILEEM_CONFIG_DIR. A QApplication must exist.
    void start_main_window();
    /// Closes the window (saving the session) and starts a new one from the same session file.
    void restart();
    /// Destroys the window like a normal close does (it saves the session); start_main_window() follows.
    void stop();
    bool started() const { return window_ != nullptr; }
    fileem::ui::MainWindow& main_window();
    bool main_window_visible() const;
    /// Writes keys into the session file before the window starts (a session someone left behind).
    static void edit_session(const std::filesystem::path& config_dir, const std::function<void(Session&)>& edit);

    // ---- the widgets ----
    fileem::ui::FileTab& tab();
    fileem::ui::FileTable& table();
    fileem::ui::FolderTree& tree();
    Session& session();
    /// The folders the tab showed, in order (every completed navigation).
    const std::vector<std::filesystem::path>& shown_dirs() const { return shown_; }

    // ---- waiting ----
    /// Pumps the event loop until `condition` holds or `timeout` passes; returns the condition.
    bool wait_until(const std::function<bool()>& condition,
                    std::chrono::milliseconds timeout = std::chrono::seconds(10));
    /// Waits until nothing is loading (navigations, refreshes, tree reads), then lets queued events run.
    void wait_idle();

    // ---- input, as a user gives it ----
    /// "Ctrl+Shift+N", "Alt+Left", "Page Down", "Escape", "Enter" ...
    void press(const std::string& keys);
    /// The same keys sent to another top-level window (the progress window ...).
    void press_in(QWidget& window, const std::string& keys);
    void type(const std::string& text);
    void click_header(fileem::columns::Column column);
    void click_crumb(const std::string& label);
    /// A mouse click at a point of the widget (viewport coordinates).
    void click_at(QWidget* widget, const QPoint& pos, Qt::MouseButton button = Qt::LeftButton);
    /// One mouse event as the hand makes it: on `widget` at `pos` (its coordinates), `buttons` held.
    void send_mouse(QWidget* widget, QEvent::Type type, const QPoint& pos, Qt::MouseButton button,
                    Qt::MouseButtons buttons, Qt::KeyboardModifiers modifiers = Qt::NoModifier);
    /// Drags with the left button from `from` (a point of `source`) and drops at `to` (a point of
    /// `target`): the press and the first moves go to the source, which starts the drag (its own event
    /// loop); the rest of the moves and the release arrive from timers while that loop runs. Returns
    /// after the drag ended. Drags between widgets of this application only (never another program).
    void drag(QWidget* source, const QPoint& from, QWidget* target, const QPoint& to,
              Qt::KeyboardModifiers modifiers = Qt::NoModifier);
    /// The tree's node for a path (loaded nodes only), or null.
    fileem::ui::TreeNode* tree_node(const std::filesystem::path& p);
    /// Expands the tree down to `dir` the way a user opens the arrows (those nodes are the user's).
    void expand_in_tree(const std::filesystem::path& dir);
    void right_click_in_tree(fileem::ui::TreeNode* node);

    // ---- the list ----
    std::vector<std::string> list_names();
    std::vector<std::string> selected_names();
    /// Selects exactly these names (like clicking them).
    void select_names(const std::vector<std::string>& names);

    // ---- context menus ----
    /// A right click on the row of `name` (its name cell), the way a user gives it; the menu opens.
    void right_click_row(const std::string& name);
    /// A right click below the last row.
    void right_click_empty();
    /// The menu that is open (the list's or the tree's), or null.
    QMenu* open_menu();
    /// The row's point (the name cell in Details, the item in the other views) in `view_widget()`'s coordinates.
    QPoint row_point(const std::string& name);

    // ---- the shown view (Details or one of the grid views) ----
    /// The widget that gets the mouse: the table's viewport or the grid.
    QWidget* view_widget();
    /// The active tab's grid, or null while that tab has only used Details.
    fileem::ui::FileGrid* grid();
    /// The row showing `name`; throws when there is none.
    int row_of(const std::string& name);
    /// A click or double-click on an item of the shown view, with modifiers held.
    void click_item(const std::string& name, Qt::KeyboardModifiers modifiers = Qt::NoModifier, bool dbl = false);
    /// A turn of the wheel over the shown view (`delta` 120 is one notch up).
    void wheel(int delta, Qt::KeyboardModifiers modifiers = Qt::NoModifier);

    // ---- dialogs (they open window-modal and never block: see ui/dialogs.h) ----
    /// The open dialog, or null.
    QDialog* dialog();
    /// Waits for a dialog to open; throws when none does.
    QDialog& wait_dialog();
    /// Replaces the name field's selection with `text` (the extension stays) and clicks OK.
    void answer_dialog(const std::string& text);
    void click_dialog_button(const std::string& text);
    /// The error line of a name dialog, empty when none shows.
    std::string dialog_error();
    /// All the text a dialog shows (labels, lists, fields).
    std::string dialog_text();
    /// Waits until no file operation is running (a long-held one makes this time out).
    void wait_operations();

    // ---- fakes ----
    /// Where Trash operations go; the default is a Trash this system "doesn't have" (so Delete asks
    /// to delete permanently): nothing ever reaches the real Trash.
    void set_trash(std::shared_ptr<fileem::ops::trash::Backend> backend);
    std::shared_ptr<ListingGate> hold_listing(const std::filesystem::path& dir);
    /// Counts the selection changes of the active table from now on.
    void count_selection_changes();
    int selection_changes() const { return selection_changes_; }

private:
    void connect_window();

    std::unique_ptr<fileem::ui::MainWindow> window_;
    std::vector<std::filesystem::path> shown_;
    std::vector<std::shared_ptr<ListingGate>> gates_;
    int selection_changes_ = 0;
};

}  // namespace fileem::bdd
