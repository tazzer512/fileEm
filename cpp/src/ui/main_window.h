#pragma once
// The main window (port of MainWindow): toolbar, one side (folder tree + tab), the commands and the
// one key filter. M6 has the navigation commands; the second side, preview, theme and About are
// placeholders in the toolbar until their milestones.

#include <QAction>
#include <QMainWindow>
#include <QToolBar>
#include <filesystem>
#include <memory>
#include <set>
#include <vector>

#include "core/autosave.h"
#include "platform/volumes.h"
#include "ui/explorer_side.h"
#include "ui/operation_ui.h"
#include "ui/qt_ticker.h"
#include "ui/services.h"

namespace fileem::ui {

class MainWindow : public QMainWindow {
    Q_OBJECT

public:
    /// `session`: the settings to use; null loads the user's own (`Session::load()`).
    explicit MainWindow(std::unique_ptr<Session> session = nullptr, QWidget* parent = nullptr);
    ~MainWindow() override;

    Services& services() { return *services_; }
    ExplorerSide& left() { return *left_; }
    FileTab* tab() const { return left_->active_tab(); }
    bool is_dual() const { return false; }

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
    /// Asks for a new name over this window and renames; `on_renamed` gets the old and the new path.
    void rename(const std::filesystem::path& src,
                std::function<void(const std::filesystem::path&, const std::filesystem::path&)> on_renamed = nullptr);
    /// Asks, then moves to the Trash (or deletes for good: `permanent`, or no Trash here).
    void delete_selection(bool permanent);
    void delete_paths(const std::vector<std::filesystem::path>& paths, bool permanent);
    void clipboard_put(bool cut);
    void clipboard_put(const std::vector<std::filesystem::path>& paths, bool cut);
    void paste();
    void paste_into(const std::filesystem::path& target);
    /// Copies items next to themselves ("name - Copy").
    void duplicate(const std::vector<std::filesystem::path>& paths);
    /// Runs an operation with progress; its folders are refreshed when it ends.
    ops::Handle run_operation(ops::Kind kind, const std::vector<std::filesystem::path>& sources,
                              const std::filesystem::path& target);
    /// Refreshes every tab and tree item showing one of `dirs`.
    void refresh_dirs(const std::set<std::filesystem::path>& dirs);
    OperationUi& operations() { return *operations_; }

    /// Copies the window and the sides' state into the session (the autosave does it every 2 s).
    void collect_session();
    /// Writes the session now.
    void save_session();
    Autosave& autosave() { return *autosave_; }
    platform::volumes::VolumeMonitor& volume_monitor() { return *volumes_; }

    QToolBar* toolbar() const { return toolbar_; }
    /// The toolbar's actions by object name ("back", "forward", "up", "refresh", "hidden", ...).
    QAction* toolbar_action(const QString& name) const;
    /// Whether anything is still loading (tabs, the tree).
    bool busy() const;
    /// Whether a file operation is still running.
    bool operations_running() const { return operations_->running_count() > 0; }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
    void closeEvent(QCloseEvent* event) override;

private:
    bool handle_key(QKeyEvent* e, QWidget* focus);
    void build_toolbar();
    void update_toolbar();
    void create_in(const std::filesystem::path& dir, bool folder);
    /// Refreshes the views of `dir`; the active tab selects `item`.
    void show_created(const std::filesystem::path& dir, const std::filesystem::path& item);
    QAction* add_action(const QString& name, const QString& text, const QIcon& icon, const QString& tip);

    std::unique_ptr<Services> services_;
    bool show_hidden_ = false;
    OperationUi* operations_ = nullptr;
    ExplorerSide* left_ = nullptr;
    QToolBar* toolbar_ = nullptr;
    QtTicker ticker_;
    std::unique_ptr<Autosave> autosave_;
    std::unique_ptr<platform::volumes::VolumeMonitor> volumes_;
};

}  // namespace fileem::ui
