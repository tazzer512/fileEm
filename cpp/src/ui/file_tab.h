#pragma once
// One tab of a side (port of FileTab): address bar, filter, the file list and the status line for a
// single folder. All file system work of a navigation runs in a job (the listing, the checks
// whether the path is a file or exists, the watch registration); results that are no longer wanted
// are dropped by generation. The folder is watched, and changes refresh the list.

#include <QLabel>
#include <QLineEdit>
#include <QWidget>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <stop_token>
#include <vector>

#include "core/jobs.h"
#include "core/nav_history.h"
#include "platform/dir_watcher.h"
#include "ui/address_bar.h"
#include "ui/file_list_model.h"
#include "ui/file_table.h"
#include "ui/services.h"

namespace fileem::ui {

class FileTab : public QWidget {
    Q_OBJECT

public:
    FileTab(Services& services, std::function<bool()> show_hidden, const std::filesystem::path& initial,
            QWidget* parent = nullptr);
    ~FileTab() override;

    /// The folder shown; empty until the first listing arrived.
    const std::filesystem::path& current_dir() const { return current_dir_; }
    FileTable* table() const { return table_; }
    AddressBar* address() const { return address_; }
    QLineEdit* filter() const { return filter_; }
    QLabel* status() const { return status_; }
    FileListModel& list_model() { return model_; }

    // ---- navigation ----
    /// Opens a folder; a file path opens its folder with the file selected.
    void navigate_to(const std::filesystem::path& p);
    /// Opens the folder holding `p` with `p` selected.
    void show_item(const std::filesystem::path& p);
    void back();
    void forward();
    void up();
    bool can_go_back() const { return history_.can_go_back(); }
    bool can_go_forward() const { return history_.can_go_forward(); }
    bool can_go_up() const {
        return !current_dir_.empty() && current_dir_.has_parent_path() && current_dir_.parent_path() != current_dir_;
    }
    /// Reloads the listing keeping the selection (or selecting `select`).
    void refresh();
    void refresh(const std::filesystem::path& select);
    /// A refresh the watcher asked for: coalesced and throttled.
    void request_refresh();
    /// The hidden-files switch or the filter changed what shows.
    void update_predicate();

    // ---- selection and focus ----
    std::vector<std::filesystem::path> selected_paths() const { return table_->selected_paths(); }
    std::vector<FileEntry> selected_entries() const { return table_->selected_entries(); }
    void select_all();
    void focus_table();
    void edit_address() { address_->edit(); }
    void focus_filter();
    /// Stops watching the folder (and the one being opened): used when watching is switched off.
    void stop_watching();

    // ---- state (the test driver reads these too) ----
    /// A navigation or a refresh is still listing.
    bool busy() const { return navigating_ || refreshing_ || refresh_pending_; }
    bool navigating() const { return navigating_; }
    bool is_watching() const { return watch_ != nullptr; }
    QString status_text() const { return status_->text(); }
    /// The names of the rows shown, in order.
    std::vector<std::string> shown_names() const;
    void set_status_note(const QString& note);

    /// Test hook: called in the listing job (navigation and refresh) after the folder was read,
    /// with the folder and the job's stop token. Blocking in it holds the listing.
    using ListingHook = std::function<void(const std::filesystem::path&, std::stop_token)>;
    static void set_after_listing(ListingHook hook);

signals:
    /// A listing was shown (a navigation completed).
    void navigated(FileTab* tab);
    /// The folders below the shown folder changed (the tree should reload it).
    void folders_changed(const std::filesystem::path& dir);
    void selection_changed();
    void history_changed();
    void open_requested();

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    struct WatchSlot {
        void attach(platform::WatchHandle h);
        void close();
        std::mutex mutex;
        platform::WatchHandle handle;
        bool closed = false;
        /// A change was reported before the listing was shown (UI thread).
        bool changed = false;
    };
    struct Listing {
        std::filesystem::path dir;
        std::optional<std::filesystem::path> select;
        std::vector<FileEntry> entries;
    };

    void go(const std::filesystem::path& dir, std::optional<std::filesystem::path> select, bool record,
            int history_step, bool may_be_file, bool nearest_existing);
    void start_load(JobHandle next);
    void finish_refresh();
    void watch_reported(const std::shared_ptr<WatchSlot>& w);
    void close_watch();
    void directory_changed();
    void update_status();
    void show_listing(std::vector<FileEntry> entries);

    Services& services_;
    std::function<bool()> show_hidden_;
    FileListModel model_;
    FileTable* table_ = nullptr;
    AddressBar* address_ = nullptr;
    QLineEdit* filter_ = nullptr;
    QLabel* status_ = nullptr;

    std::filesystem::path current_dir_;
    NavHistory history_;
    Generation generation_;
    JobHandle load_;
    JobHandle space_job_;
    bool navigating_ = false;
    bool refreshing_ = false;
    bool refresh_pending_ = false;
    std::shared_ptr<std::atomic<long long>> last_list_ms_ = std::make_shared<std::atomic<long long>>(0);
    std::int64_t free_space_ = -1;
    QString note_;
    std::shared_ptr<WatchSlot> watch_;
    std::shared_ptr<WatchSlot> next_watch_;
};

}  // namespace fileem::ui
