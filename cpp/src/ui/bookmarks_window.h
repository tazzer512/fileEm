#pragma once
// The Manage bookmarks window (port of ui/BookmarksDialog): every bookmark with open, rename, remove and reorder.
// Changes apply at once and the list is live (the main window reloads it whenever the bookmarks change). Like the
// other secondary windows it is parentless and kept above the main window, so dialogs on the main window never
// block it. Which bookmarked folders still exist is checked in a job: a bookmark on a dead mount must not hang the UI.

#include <QListWidget>
#include <QPushButton>
#include <QWidget>
#include <filesystem>
#include <functional>
#include <set>
#include <stop_token>

#include "core/bookmarks.h"
#include "core/jobs.h"

namespace fileem::ui {

class MainWindow;
struct Services;

class BookmarksWindow : public QWidget {
    Q_OBJECT

public:
    BookmarksWindow(MainWindow& main, Services& services, Bookmarks& bookmarks);
    ~BookmarksWindow() override;

    /// Shows the bookmarks again (after any change), keeping the selected one selected.
    void reload();

    /// Opens the selected bookmark in the main window's active tab and closes this window.
    void open_selected();
    void rename_selected();
    void remove_selected();
    void move_selected(int delta);

    // ---- test hooks ----
    QListWidget* list() const { return list_; }
    QPushButton* button(const QString& text) const;
    /// Selects the bookmark of `dir`; false when the list has none.
    bool select(const std::filesystem::path& dir);
    /// The text a row shows ("name\npath", "(not found)" for a folder that is gone).
    QString row_text(int row) const;
    /// Called first in each check for missing folders, on its thread (tests hold a check there).
    using CheckHook = std::function<void(const std::stop_token&)>;
    static void set_check_hook_for_tests(CheckHook hook);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void closeEvent(QCloseEvent* event) override;

private:
    bool handle_key(QKeyEvent* event);
    std::filesystem::path selected_path() const;
    void select_row(int row);
    void update_buttons();
    void check_missing();

    MainWindow& main_;
    Services& services_;
    Bookmarks& bookmarks_;
    QListWidget* list_ = nullptr;
    QPushButton* open_ = nullptr;
    QPushButton* rename_ = nullptr;
    QPushButton* remove_ = nullptr;
    QPushButton* up_ = nullptr;
    QPushButton* down_ = nullptr;
    QWidget* placeholder_ = nullptr;
    std::set<std::filesystem::path> missing_;
    JobHandle check_job_;
    bool checking_ = false;       // a check runs (at most one)
    bool check_pending_ = false;  // a reload asked for another check meanwhile
};

}  // namespace fileem::ui
