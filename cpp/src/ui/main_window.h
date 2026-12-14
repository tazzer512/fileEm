#pragma once
// The main window: toolbar, one or two sides (folder tree + tabs), the F-key
// bar, the commands and the one key filter, and the preview (floating, or docked on the right of the sides).
// Theme and About are placeholders in the toolbar until their milestones.

#include <QAction>
#include <QDialog>
#include <QMainWindow>
#include <QMenu>
#include <QPointer>
#include <QPushButton>
#include <QSplitter>
#include <QToolBar>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <stop_token>
#include <string>
#include <vector>

#include "core/autosave.h"
#include "core/bookmarks.h"
#include "core/recent_files.h"
#include "core/search_history.h"
#include "core/jobs.h"
#include "platform/volumes.h"
#include "ui/explorer_side.h"
#include "ui/menu_model.h"
#include "ui/operation_ui.h"
#include "ui/qt_ticker.h"
#include "ui/services.h"

namespace fileem::ui {

class PropertiesWindow;
class PreviewWindow;
class SearchWindow;
class Base64Window;
class BookmarksWindow;
class DragGesture;

/// Ejects drives for a main window. Both calls block and run on a job; tests put in a
/// fake (`MainWindow::set_ejector`), so nothing is ever ejected for real.
class DriveEjector {
public:
    virtual ~DriveEjector() = default;
    /// Every mount point that goes away with the drive holding `root`, `root` first.
    virtual std::vector<std::filesystem::path> drive(const std::filesystem::path& root) { return {root}; }
    /// Unmounts `roots` and powers the drive off where the system can; throws with the reason to show. `stop` is
    /// requested when the window closes meanwhile.
    virtual void eject(const std::vector<std::filesystem::path>& roots, const std::stop_token& stop) = 0;
};

class MainWindow : public QMainWindow {
    Q_OBJECT

public:
    /// `session`: the settings to use; null loads the user's own (`Session::load()`).
    explicit MainWindow(std::unique_ptr<Session> session = nullptr, QWidget* parent = nullptr);
    ~MainWindow() override;

    Services& services() { return *services_; }
    ExplorerSide& left() { return *left_; }
    ExplorerSide& right() { return *right_; }
    /// The side the commands act on, and its shown tab.
    ExplorerSide& active_side() { return *active_; }
    FileTab* tab() const { return active_->active_tab(); }
    ExplorerSide& other_side() { return active_ == left_ ? *right_ : *left_; }
    bool is_dual() const { return dual_; }
    QSplitter* sides_splitter() const { return sides_; }
    /// The splitter of the sides and, while docked, the preview pane on its right.
    QSplitter* outer_splitter() const { return outer_; }
    PreviewWindow& preview() { return *preview_; }
    /// F3 / the toolbar's eye button: shows or hides the preview.
    void toggle_preview();

    // ---- the second side, tabs ----
    /// Shows or hides the second side (F9). Hiding it while it is active hands the focus to the left.
    void set_dual(bool on);
    void toggle_dual() { set_dual(!dual_); }
    void set_active_side(ExplorerSide* side);
    /// Tab: the other side becomes active (only with the second side shown).
    void switch_side();
    /// Ctrl+T / Ctrl+W on the active side.
    void new_tab();
    void close_tab();
    /// Shows the second side if needed and opens `dir` in its tab.
    void open_in_other_side(const std::filesystem::path& dir);
    /// F5 / F6: asks for a target folder (the other side's folder, editable), then copies or moves.
    /// Only with the second side shown.
    void transfer_to_other(bool move);
    void transfer_to_other(const std::vector<std::filesystem::path>& sources, bool move);
    /// The F-key bar's button for "F2", "F3", "F5", "F6", "F7", "F8", "F9" or "Tab".
    QPushButton* fkey_button(const QString& key) const;

    bool show_hidden() const { return show_hidden_; }
    void set_show_hidden(bool on);

    // ---- commands (they act on the active side's active tab) ----
    void open_selection();
    void refresh_active();
    void edit_address();
    void focus_filter();
    void select_all();
    void toggle_hidden() { set_show_hidden(!show_hidden_); }

    // File commands. The zero-argument ones act on the active tab's selection; the others take
    // explicit paths so the tree and the context menus (M9) share them.
    void new_folder();
    void new_folder_in(const std::filesystem::path& dir);
    void new_file_in(const std::filesystem::path& dir);
    void rename_selection();
    /// Tests: called first in every New folder / New file / Rename job (on its thread, before any file-system call)
    /// with the folder or item it is about; nullptr removes it.
    using NameJobHook = std::function<void(const std::filesystem::path&)>;
    static void set_name_job_hook_for_tests(NameJobHook hook);
    /// Whether the macOS keys work (Cmd+Down opens, Cmd+Up goes up, Cmd+Backspace deletes; Qt's Control is
    /// Cmd there): on macOS, or as tests set it (nullopt: back to the OS).
    static bool mac_keys();
    static void set_mac_keys_for_tests(std::optional<bool> on);
    /// Asks for a new name over `owner` (null: this window) and renames; `on_renamed` gets the old and the new path.
    void rename(const std::filesystem::path& src,
                std::function<void(const std::filesystem::path&, const std::filesystem::path&)> on_renamed = nullptr,
                QWidget* owner = nullptr);
    /// Asks, then moves to the Trash (or deletes for good: `permanent`, or no Trash here).
    void delete_selection(bool permanent);
    /// Asks over `owner` (null: this window); `ended` runs once the operation ended (not when the question is
    /// cancelled), whether it succeeded, failed or was cancelled.
    void delete_paths(const std::vector<std::filesystem::path>& paths, bool permanent, QWidget* owner = nullptr,
                      std::function<void()> ended = nullptr);
    void clipboard_put(bool cut);
    void clipboard_put(const std::vector<std::filesystem::path>& paths, bool cut);
    void paste();
    void paste_into(const std::filesystem::path& target);
    /// Copies items next to themselves ("name - Copy").
    void duplicate(const std::vector<std::filesystem::path>& paths);
    /// Zips items into one archive next to them and selects it when done.
    void compress(const std::vector<std::filesystem::path>& paths);
    /// Extracts an archive (zip, 7z, rar) next to itself and selects what came out: a folder named after it
    /// (`to_folder`), or its single top-level item as itself.
    void extract(const std::filesystem::path& archive, bool to_folder);
    /// Extracts only `entries` (file and folder paths in the archive, as its preview lists them) into `target`, each
    /// as itself, and selects what came out when the active tab shows `target` (the preview's archive browser).
    void extract_entries(const std::filesystem::path& archive, const std::vector<std::string>& entries,
                         const std::filesystem::path& target);
    /// "Copy path": the paths as text on the clipboard, one per line.
    void copy_paths(const std::vector<std::filesystem::path>& paths);
    void open_terminal(const std::filesystem::path& dir);
    /// "Run command…": asks for a command and runs it in `dir` with `files` as its arguments, in the
    /// background or in a terminal (the box is remembered, session `run.terminal`; the commands are `run.history.<i>`).
    void run_command(const std::filesystem::path& dir, const std::vector<std::filesystem::path>& files);
    SearchHistory& run_history() { return *run_history_; }
    /// Tab / Shift+Tab: the focus goes round the tree, the files and the second side's files (when it shows).
    void cycle_focus(bool back);
    void reveal(const std::filesystem::path& p);
    /// Ctrl+D's toggle: bookmarks the folder, or removes its bookmark.
    void toggle_bookmark(const std::filesystem::path& dir);
    /// Both sides' bookmarks (the list shared by the trees; saved on every change).
    Bookmarks& bookmarks() { return *bookmarks_; }
    /// Asks for a bookmark's new name (over `owner`, null: this window); a blank name is the folder's own.
    void rename_bookmark(const std::filesystem::path& dir, QWidget* owner = nullptr);
    /// Opens a bookmark in the active tab and focuses its list.
    void open_bookmark(const std::filesystem::path& dir);
    /// The Manage bookmarks window (Ctrl+Shift+B): opened, or raised when it is open already.
    /// The toolbar's Tools menu (asked for 2026-12-08): Base64 encode / decode.
    QMenu* tools_menu() const { return tools_menu_; }
    /// Opens the Base64 tool (one window; shown again when it is open).
    Base64Window* open_base64();
    Base64Window* base64_window() const;
    BookmarksWindow* manage_bookmarks();
    /// The Manage bookmarks window while it is open, else null.
    BookmarksWindow* bookmarks_window() const;

    // ---- drives ----
    /// Safely removes the drive at `root` with all its other mounted partitions (the whole drive goes, as on Windows
    /// and macOS). Refused while a file operation uses one of them. Tabs on them move to the home folder first and
    /// the trees stop watching there (an open folder can keep the drive busy); then it is ejected on a job and a
    /// message says it can be unplugged, or why not.
    void eject(const std::filesystem::path& root, const std::string& label);
    /// An eject of the drive at `root` is running (also for the other partitions of the drive once they are known).
    bool is_ejecting(const std::filesystem::path& root) const;
    /// Whether `dir` is on a drive being ejected.
    bool on_ejecting_drive(const std::filesystem::path& dir) const;
    /// Tests: ejects through `ejector` instead of the system's.
    void set_ejector(std::shared_ptr<DriveEjector> ejector) { ejector_ = std::move(ejector); }
    /// Tests: the drive list comes from `lister` (polled every `interval`) instead of the system.
    void set_volume_lister(platform::volumes::VolumeMonitor::Lister lister,
                           std::chrono::milliseconds interval = platform::volumes::VolumeMonitor::kInterval);
    /// Runs an operation with progress; its folders are refreshed when it ends. `finished` is called after
    /// that with the ended operation (still on the UI thread).
    ops::Handle run_operation(ops::Kind kind, const std::vector<std::filesystem::path>& sources,
                              const std::filesystem::path& target,
                              std::function<void(const ops::Handle&)> finished = nullptr);
    /// Files dropped into `target` (from a list, a tree or another application): asks Move (the
    /// default) / Copy / Cancel once the drag has completely ended, then runs the operation.
    void drop(const std::vector<std::filesystem::path>& files, const std::filesystem::path& target);
    /// Runs `then` once the drag of `source` ended (its `finish()`), after `drag_done_timeout()` at the
    /// latest; at once (after the current event) for no source, a drag from another application.
    void after_drag(DragGesture* source, std::function<void()> then);
    /// How long to wait for a drag's end before asking anyway (2 s; tests may shorten it).
    void set_drag_done_timeout(std::chrono::milliseconds timeout) { drag_done_timeout_ = timeout; }
    /// The Move / Copy / Cancel question of a drop.
    void move_or_copy(const std::vector<std::filesystem::path>& files, const std::filesystem::path& target);
    /// Refreshes every tab and tree item showing one of `dirs`.
    void refresh_dirs(const std::set<std::filesystem::path>& dirs);
    OperationUi& operations() { return *operations_; }

    /// Opens a Properties window (non-modal) for the paths; the active selection's one is Alt+Enter.
    /// `entries`: the listed entries of `paths` when the caller has them (the window then reads nothing more
    /// than the link target and owner; without them its job reads the entries first).
    void show_properties(const std::vector<std::filesystem::path>& paths, QWidget* owner = nullptr,
                         std::vector<FileEntry> entries = {});
    void properties_selection();
    /// The Properties windows still open, oldest first.
    std::vector<PropertiesWindow*> properties_windows() const;

    // ---- search ----
    /// Opens a search window for `dir` and everything below it (Ctrl+Shift+F, "Search in folder..."); null for no
    /// folder.
    SearchWindow* search(const std::filesystem::path& dir);
    /// The open search windows, oldest first.
    std::vector<SearchWindow*> searches() const;
    /// The last search patterns, shared by every search window.
    SearchHistory& search_history() { return *search_history_; }
    RecentFiles& recent_files() { return *recent_; }
    /// Opens a file with its program and puts it first in the recent files. `on_error` gets the reason.
    void open_file(const std::filesystem::path& file, std::function<void(const std::string&)> on_error);
    /// Reads the desktop's recent files again (in a job; the section follows when they changed).
    void load_system_recent();
    /// Previews a recent file picked in `side`'s tree (read in a job), without moving the tab.
    void preview_recent(ExplorerSide* side, const std::filesystem::path& file);
    /// A command of a recent file's menu (or the Recent files header's, `file` empty).
    void run_recent_command(const std::string& id, ExplorerSide* side, const std::filesystem::path& file);

    // ---- context menus (built per request; the model is ui/menu_model) ----
    /// What a right click in the tab's list offers right now: the selection's menu, or the folder's when
    /// nothing is selected.
    menu::Items file_menu_items(FileTab* tab);
    /// What a right click on a tree item offers (null for a header).
    menu::Items tree_menu_items(const TreeNode* node);
    /// The same as a rendered menu whose items run the commands.
    QMenu* build_file_menu(FileTab* tab);
    QMenu* build_tree_menu(ExplorerSide* side, TreeNode* node);

    /// The process was asked to end (SIGTERM, SIGHUP, SIGINT): saves the session, cancels the running
    /// operations (up to 3 s), then closes without asking.
    void terminate();
    /// The desktop asks whether the session may end (Windows logoff/shutdown): saves only, since the end can
    /// still be vetoed; the operations are stopped by QCoreApplication::aboutToQuit.
    void end_session();

    /// Copies the window and the sides' state into the session (the autosave does it every 2 s).
    void collect_session();
    /// Writes the session now.
    void save_session();
    Autosave& autosave() { return *autosave_; }
    platform::volumes::VolumeMonitor& volume_monitor() { return *volumes_; }

    QToolBar* toolbar() const { return toolbar_; }
    /// The toolbar's View menu: Explorer's views with the active tab's checked (rebuilt now, and at every opening).
    QMenu* view_menu();
    /// The palette button's menu (families, then Light and Dark), its marks set as on opening.
    QMenu* theme_menu() {
        sync_theme_menu();
        return theme_menu_;
    }
    /// What the About box says: version, build date, Qt version and the system.
    static QString about_text();
    /// Opens the About box (the info button).
    QDialog* show_about();
    /// The toolbar's actions by object name ("back", "forward", "up", "refresh", "hidden", ...).
    QAction* toolbar_action(const QString& name) const;
    /// Whether anything is still loading (tabs, the tree).
    bool busy() const;
    /// Whether a file operation is still running.
    bool operations_running() const { return operations_->running_count() > 0; }
    /// True once the window closed although an operation did not stop within the quit timeout (a
    /// copy stuck in a kernel read). The process must then end without joining that thread
    /// (main() calls quick_exit).
    bool operations_abandoned() const { return abandoned_; }
    /// Before main() ends the process without destructors (abandoned operations): stops the autosave
    /// and waits for its write in flight, so no temp file is left in the config folder.
    void prepare_abandon();
    /// How long "Stop and quit" waits for the operations to stop (15 s; tests shorten it).
    void set_quit_timeout(std::chrono::milliseconds timeout) { quit_timeout_ = timeout; }
    /// How long terminate() (SIGTERM, end of session) waits for the operations to stop (3 s; tests shorten it).
    void set_terminate_timeout(std::chrono::milliseconds timeout) { terminate_timeout_ = timeout; }
    /// F5/F6 target checks still held (finished ones are dropped by the next one; tests).
    std::size_t target_checks() const { return target_jobs_.size(); }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
    void closeEvent(QCloseEvent* event) override;
    void showEvent(QShowEvent* event) override;

private:
    bool handle_key(QKeyEvent* e, QWidget* focus);
    void build_toolbar();
    void sync_theme_menu();
    /// The current theme into the session (theme.name, theme.dark).
    void remember_theme();
    QWidget* build_function_bar();
    void apply_sides_split();
    void apply_preview_split();
    void show_docked_preview(QWidget* pane);
    void hide_docked_preview(QWidget* pane);
    /// The active tab's selection (or focus) changed: the preview follows it.
    void tab_selection_changed(ExplorerSide* side, FileTab* tab);
    void update_toolbar();
    /// The bookmark button shows whether the active tab's folder is bookmarked.
    void update_bookmark_button();
    void create_in(const std::filesystem::path& dir, bool folder);
    /// The New folder / New file dialog, once the free name was found.
    void ask_new_name(const std::filesystem::path& dir, bool folder, const std::string& initial);
    /// A rename's job ended: an error, or the tabs, bookmarks and views follow it.
    void renamed(const std::filesystem::path& src, const std::filesystem::path& target, const std::string& old_name,
                 const std::string& error, QWidget* parent,
                 const std::function<void(const std::filesystem::path&, const std::filesystem::path&)>& on_renamed);
    menu::Environment menu_environment(bool bookmarked) const;
    void run_file_command(const std::string& id, FileTab* tab, const std::vector<std::filesystem::path>& sel,
                          bool single_dir, const std::filesystem::path& dir);
    void run_tree_command(const std::string& id, ExplorerSide* side, const std::filesystem::path& dir);
    /// Commands the file list's and the tree's menus share, on explicit paths. False for an id it doesn't know.
    bool run_common_command(const std::string& id, const std::vector<std::filesystem::path>& paths);
    /// Refreshes the views of `dir`; the active tab selects `item`.
    void show_created(const std::filesystem::path& dir, const std::filesystem::path& item);
    /// Closing with operations running: asks, then cancels them, waits for their cleanup (the event
    /// loop keeps running) and closes.
    void ask_quit_with_operations();
    /// Closes the Properties windows and hides the progress window (top-level, not children).
    void close_satellite_windows();
    QAction* add_action(const QString& name, const QString& text, const QIcon& icon, const QString& tip);
    void start_volumes(platform::volumes::VolumeMonitor::Lister lister, std::chrono::milliseconds interval);
    void bookmarks_changed();
    /// The recent files changed: both trees show them.
    void recent_changed();
    void ejecting_changed();
    void eject_finished(const std::vector<std::filesystem::path>& roots);
    /// Runs `then` once no tab of `tabs` shows a folder on `roots`, or after `tries` x 100 ms.
    void when_left(std::vector<QPointer<FileTab>> tabs, std::vector<std::filesystem::path> roots, int tries,
                   std::function<void()> then);

    std::unique_ptr<Services> services_;
    bool show_hidden_ = false;
    std::unique_ptr<Bookmarks> bookmarks_;
    bool quit_confirmed_ = false;
    bool discard_edits_confirmed_ = false;  // quitting drops the preview's unsaved edit (asked)
    bool stopping_ = false;
    bool abandoned_ = false;
    std::chrono::milliseconds quit_timeout_{15000};
    bool dual_ = false;
    bool sides_split_pending_ = false;
    std::vector<QPointer<PropertiesWindow>> properties_;
    std::vector<QPointer<SearchWindow>> searches_;
    std::unique_ptr<SearchHistory> search_history_;
    std::unique_ptr<SearchHistory> run_history_;
    std::unique_ptr<RecentFiles> recent_;
    /// The desktop's recent files as last read (platform/recent_system, in a job), merged into the section.
    std::vector<RecentEntry> system_recent_;
    JobHandle recent_job_;
    bool recent_reading_ = false;
    std::uint64_t recent_preview_ = 0;  // the latest recent-file preview; older reads are dropped
    QTimer* recent_timer_ = nullptr;
    std::vector<JobHandle> target_jobs_;
    QPointer<QDialog> quit_dialog_;
    std::optional<std::chrono::steady_clock::time_point> terminate_deadline_;
    std::chrono::milliseconds terminate_timeout_{3000};
    std::chrono::milliseconds drag_done_timeout_{2000};
    OperationUi* operations_ = nullptr;
    ExplorerSide* left_ = nullptr;
    ExplorerSide* right_ = nullptr;
    ExplorerSide* active_ = nullptr;
    QSplitter* sides_ = nullptr;
    QSplitter* outer_ = nullptr;
    bool preview_split_pending_ = false;
    bool shown_once_ = false;
    std::unique_ptr<PreviewWindow> preview_;
    QWidget* function_bar_ = nullptr;
    std::vector<QPushButton*> fkeys_;
    QToolBar* toolbar_ = nullptr;
    QMenu* view_menu_ = nullptr;
    QMenu* theme_menu_ = nullptr;
    QtTicker ticker_;
    std::unique_ptr<Autosave> autosave_;
    std::unique_ptr<platform::volumes::VolumeMonitor> volumes_;
    QPointer<BookmarksWindow> bookmarks_window_;
    QPointer<Base64Window> base64_window_;
    QMenu* tools_menu_ = nullptr;
    /// New folder / New file / Rename jobs under way (busy() while there are).
    int name_jobs_ = 0;
    std::shared_ptr<DriveEjector> ejector_;
    /// Roots of the drives being ejected.
    std::set<std::filesystem::path> ejecting_;
    std::vector<JobHandle> eject_jobs_;
};

}  // namespace fileem::ui
