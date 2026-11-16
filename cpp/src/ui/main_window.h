#pragma once
// The main window (port of MainWindow): toolbar, one side (folder tree + tab), the commands and the
// one key filter. M6 has the navigation commands; the second side, preview, theme and About are
// placeholders in the toolbar until their milestones.

#include <QAction>
#include <QMainWindow>
#include <QToolBar>
#include <memory>

#include "core/autosave.h"
#include "platform/volumes.h"
#include "ui/explorer_side.h"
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

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
    void closeEvent(QCloseEvent* event) override;

private:
    bool handle_key(QKeyEvent* e, QWidget* focus);
    void build_toolbar();
    void update_toolbar();
    QAction* add_action(const QString& name, const QString& text, const QIcon& icon, const QString& tip);

    std::unique_ptr<Services> services_;
    bool show_hidden_ = false;
    ExplorerSide* left_ = nullptr;
    QToolBar* toolbar_ = nullptr;
    QtTicker ticker_;
    std::unique_ptr<Autosave> autosave_;
    std::unique_ptr<platform::volumes::VolumeMonitor> volumes_;
};

}  // namespace fileem::ui
