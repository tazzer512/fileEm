#pragma once
// A search window (port of ui/SearchWindow): finds files and folders by name (file_search patterns) in a folder and
// everything below it. One window per search, parentless and kept above the main window like the Properties window
// (a dialog over the main window must not block it). The walk is a job; results queue up and reach the table in
// batches, with at most one update posted at a time. Starting again, Stop, Escape and closing cancel it. The result
// commands reuse the main window's owner-taking ones, so their dialogs open over this window.

#include <QCheckBox>
#include <QComboBox>
#include <QLabel>
#include <QPushButton>
#include <QSortFilterProxyModel>
#include <QTableView>
#include <QWidget>
#include <filesystem>
#include <functional>
#include <stop_token>
#include <memory>
#include <string>
#include <vector>

#include "core/file_entry.h"
#include "core/jobs.h"
#include "core/search_history.h"
#include "core/search_results.h"

namespace fileem::ui {

class MainWindow;
struct Services;

/// The results in the order they were found (the view sorts through a proxy).
class SearchResultsModel : public QAbstractTableModel {
    Q_OBJECT

public:
    explicit SearchResultsModel(std::filesystem::path root, QObject* parent = nullptr)
        : QAbstractTableModel(parent), root_(std::move(root)) {}

    int rowCount(const QModelIndex& parent = {}) const override;
    int columnCount(const QModelIndex& parent = {}) const override;
    QVariant data(const QModelIndex& index, int role) const override;
    QVariant headerData(int section, Qt::Orientation orientation, int role) const override;

    /// The results with their Folder text (computed once per result, not per sort comparison).
    const std::vector<search_results::Row>& rows() const { return rows_; }
    const search_results::Row& row(int r) const { return rows_[static_cast<std::size_t>(r)]; }
    const FileEntry& at(int r) const { return row(r).entry; }
    void clear();
    void append(std::vector<FileEntry> batch);
    /// Replaces the row showing `old_path` (when it still does) with `entry`; false when no row shows it.
    bool replace(const std::filesystem::path& old_path, FileEntry entry);
    /// Removes the rows whose paths are in `gone`; returns how many went.
    std::size_t remove(const std::vector<std::filesystem::path>& gone);
    const std::filesystem::path& root() const { return root_; }

private:
    std::filesystem::path root_;
    std::vector<search_results::Row> rows_;
};

/// Sorts the results by search_results::less; unsorted (column -1) keeps the order they were found in.
class SearchSortModel : public QSortFilterProxyModel {
    Q_OBJECT

public:
    using QSortFilterProxyModel::QSortFilterProxyModel;

protected:
    bool lessThan(const QModelIndex& left, const QModelIndex& right) const override;
};

/// The pattern box: its list is read from the history each time it opens (other windows may have added patterns),
/// keeping what is typed.
class PatternBox : public QComboBox {
    Q_OBJECT

public:
    PatternBox(SearchHistory& history, QWidget* parent);
    void showPopup() override;
    void reload();

private:
    SearchHistory& history_;
};

class SearchWindow : public QWidget {
    Q_OBJECT

public:
    SearchWindow(MainWindow& main, Services& services, SearchHistory& history, std::filesystem::path root,
                 bool show_hidden);
    ~SearchWindow() override;

    const std::filesystem::path& root() const { return root_; }
    /// Starts searching for the pattern in the field, replacing the results of an earlier search.
    void start();
    /// Stops a running search; the results so far stay.
    void stop();
    bool running() const { return current_ != nullptr; }
    /// Searches for a pattern picked from the history list.
    void pick(const QString& pattern);

    /// The selected results' paths, in view order.
    std::vector<std::filesystem::path> selected_paths() const;
    std::vector<FileEntry> selected_entries() const;
    /// A folder opens in the main window's active tab, a file with its program.
    void open(const FileEntry& e);
    /// Opens the folder holding `e` in the main window's active tab, with `e` selected.
    void show_in_folder(const FileEntry& e);
    /// Renames the one selected result (dialog over this window); the result follows, and so does whatever was found
    /// inside a renamed folder.
    void rename();
    /// Trash (or delete for good) the selected results after asking over this window; the ones that are gone when the
    /// operation ends leave the list, including what was found inside a deleted folder.
    void delete_selection(bool permanent);
    /// Runs a menu item of the results' menu.
    void run_command(const std::string& id);

    // ---- test hooks ----
    /// Called on the searching thread after each result with the count so far (tests hold a search there until it is
    /// stopped, so Escape surely meets a running one). Taken when a search starts; nullptr restores the default.
    using Pace = std::function<void(std::size_t found, const std::stop_token& stop)>;
    static void set_pace_for_tests(Pace pace);
    PatternBox* pattern_box() const { return pattern_; }
    QCheckBox* hidden_box() const { return hidden_; }
    QPushButton* go_button() const { return go_; }
    QTableView* table() const { return table_; }
    QString status_text() const { return status_->text(); }
    /// The shown results' paths, in view order.
    std::vector<std::filesystem::path> shown_paths() const;
    /// The text a cell shows (row in view order).
    QString cell_text(int row, search_results::Column column) const;
    /// The row in view order showing `name` (the first one), or -1.
    int row_of(const std::string& name) const;
    /// Selects exactly these rows (view order) and focuses the first.
    void select_rows(const std::vector<int>& rows);
    /// The right-click menu as the user would get it now (deleted when closed).
    QMenu* build_menu();

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void closeEvent(QCloseEvent* event) override;

private:
    struct Run;
    void drain(const std::shared_ptr<Run>& run);
    void finish(const std::shared_ptr<Run>& run, bool complete);
    std::string summary(const Run& run) const;
    void update_button();
    void update_placeholder();
    bool handle_result_key(QKeyEvent* e);
    void focus_main();
    void renamed(const std::filesystem::path& src, const std::filesystem::path& target);
    void remove_gone(const std::vector<std::filesystem::path>& roots);
    void track(JobHandle job);

    MainWindow& main_;
    Services& services_;
    SearchHistory& history_;
    std::filesystem::path root_;
    PatternBox* pattern_ = nullptr;
    QCheckBox* hidden_ = nullptr;
    QPushButton* go_ = nullptr;
    QLabel* status_ = nullptr;
    QLabel* placeholder_ = nullptr;
    QTableView* table_ = nullptr;
    SearchResultsModel* model_ = nullptr;
    SearchSortModel* sorted_ = nullptr;
    std::shared_ptr<Run> current_;
    /// Follow-up checks (renames, deletes) that must not outlive the window.
    std::vector<JobHandle> jobs_;
};

}  // namespace fileem::ui
