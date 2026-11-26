#include "ui/file_tab.h"

#include <QEvent>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QTimer>
#include <QVBoxLayout>
#include <atomic>
#include <chrono>

#include "core/address.h"
#include "core/formats.h"
#include "core/fs_util.h"
#include "core/list_status.h"
#include "core/listing.h"
#include "core/os.h"
#include "ui/qt_text.h"

namespace fileem::ui {

namespace fs = std::filesystem;

namespace {

std::mutex g_hook_mutex;
FileTab::ListingHook g_after_listing;

FileTab::ListingHook g_before_checks;

FileTab::ListingHook current_before_checks() {
    const std::lock_guard lock(g_hook_mutex);
    return g_before_checks;
}

FileTab::ListingHook current_hook() {
    const std::lock_guard lock(g_hook_mutex);
    return g_after_listing;
}

std::string describe(const std::error_code& ec) {
    if (ec == std::errc::permission_denied) {
        return "Access denied";
    }
    if (ec == std::errc::no_such_file_or_directory) {
        return "The folder does not exist";
    }
    if (ec == std::errc::not_a_directory) {
        return "Not a folder";
    }
    return ec.message();
}

void stop_job(JobHandle& job, bool wait) {
    job.cancel();
    if (wait) {
        job.wait(std::chrono::seconds(2));
    }
}

}  // namespace

void FileTab::set_after_listing(ListingHook hook) {
    const std::lock_guard lock(g_hook_mutex);
    g_after_listing = std::move(hook);
}

void FileTab::set_before_checks(ListingHook hook) {
    const std::lock_guard lock(g_hook_mutex);
    g_before_checks = std::move(hook);
}

void FileTab::WatchSlot::attach(platform::WatchHandle h) {
    const std::lock_guard lock(mutex);
    if (closed) {
        h.close();
    } else {
        handle = std::move(h);
    }
}

void FileTab::WatchSlot::close() {
    const std::lock_guard lock(mutex);
    closed = true;
    handle.close();
}

FileTab::FileTab(Services& services, std::function<bool()> show_hidden, const fs::path& initial, QWidget* parent)
    : QWidget(parent), services_(services), show_hidden_(std::move(show_hidden)), initial_(initial) {
    setObjectName(QStringLiteral("file-tab"));
    table_ = new FileTable(model_, *services_.session, this);
    address_ = new AddressBar(this);
    filter_ = new QLineEdit(this);
    filter_->setObjectName(QStringLiteral("filter-field"));
    filter_->setPlaceholderText(QStringLiteral("Filter (*, ?)"));
    filter_->setClearButtonEnabled(true);
    filter_->setMinimumWidth(140);
    filter_->setMaximumWidth(220);
    filter_->installEventFilter(this);
    status_ = new QLabel(this);
    status_->setObjectName(QStringLiteral("status-label"));
    status_->setContentsMargins(6, 2, 6, 2);
    status_->setTextInteractionFlags(Qt::NoTextInteraction);

    auto* top = new QHBoxLayout;
    top->setContentsMargins(6, 6, 6, 6);
    top->setSpacing(6);
    top->addWidget(address_, 1);
    top->addWidget(filter_);
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addLayout(top);
    layout->addWidget(table_, 1);
    layout->addWidget(status_);

    table_->set_drop_handling([this] { return current_dir_; },
                              [this](const std::vector<fs::path>& files, const fs::path& target) {
                                  if (services_.drop) {
                                      services_.drop(files, target);
                                  }
                              });
    connect(address_, &AddressBar::navigate, this, [this](const fs::path& p) { navigate_to(p); });
    connect(address_, &AddressBar::done, this, [this] { focus_table(); });
    connect(filter_, &QLineEdit::textChanged, this, [this] { update_predicate(); });
    connect(table_, &FileTable::open_requested, this, &FileTab::open_requested);
    connect(table_, &FileTable::sort_changed, this, [this] { update_predicate(); });
    connect(table_->selectionModel(), &QItemSelectionModel::selectionChanged, this, [this] {
        update_status();
        emit selection_changed();
    });
    connect(&model_, &QAbstractItemModel::modelReset, this, [this] { update_status(); });

    update_predicate();
    // a restored folder may be gone, or on a mount that hangs: the job finds the nearest existing one
    go(initial, std::nullopt, true, 0, false, true);
}

FileTab::~FileTab() {
    generation_.next();
    *alive_ = false;
    // a closed tab never waits for a job stuck in a kernel call (a dead mount): the jobs only hold
    // copies, their results are dropped, and the watch callback checks `alive_`
    stop_job(load_, wait_for_jobs_);
    stop_job(space_job_, wait_for_jobs_);
    close_watch();
    if (next_watch_) {
        next_watch_->close();
    }
}

std::vector<std::string> FileTab::shown_names() const {
    std::vector<std::string> out;
    for (int r = 0; r < model_.rowCount(); ++r) {
        out.push_back(model_.entry(r).name());
    }
    return out;
}

void FileTab::set_status_note(const QString& note) {
    note_ = note;
    update_status();
}

// ---- navigation ----

void FileTab::navigate_to(const fs::path& p) {
    if (p.empty()) {
        return;
    }
    go(p, std::nullopt, true, 0, true, false);  // whether p is a file is checked in the job (slow mounts)
}

void FileTab::show_item(const fs::path& p) {
    if (p.has_parent_path() && p.parent_path() != p) {
        go(p.parent_path(), p, true, 0, false, false);
    }
}

void FileTab::back() {
    if (can_go_back()) {
        go(history_.back_target(), std::nullopt, false, -1, false, false);
    }
}

void FileTab::forward() {
    if (can_go_forward()) {
        go(history_.forward_target(), std::nullopt, false, +1, false, false);
    }
}

void FileTab::up() {
    if (can_go_up()) {
        go(current_dir_.parent_path(), current_dir_, true, 0, false, false);
    }
}

void FileTab::start_load(JobHandle next) {
    load_.cancel();  // its result is stale and its work wasted
    load_ = std::move(next);
}

void FileTab::go(const fs::path& dir, std::optional<fs::path> select, bool record, int history_step, bool may_be_file,
                 bool nearest_existing) {
    const fs::path requested = address::normalize(dir);
    const std::optional<fs::path> previous = current_dir_.empty() ? std::nullopt : std::optional(current_dir_);
    const auto gen = generation_.next();
    navigating_ = true;
    // a refresh still running is cancelled below and never calls back: clear its state here, or
    // request_refresh would wait for it forever and the watcher would stop updating this tab
    refreshing_ = false;
    refresh_pending_ = false;
    note_ = QStringLiteral("Loading…");
    update_status();
    if (next_watch_) {
        next_watch_->close();  // its navigation is cancelled below
    }
    auto w = std::make_shared<WatchSlot>();
    next_watch_ = w;
    const bool watching = services_.watching;
    platform::DirWatcher* watcher = &services_.watcher;
    auto last_list = last_list_ms_;
    // copied here on the UI thread: the job may outlive the tab (closing never waits for it), so its work
    // function must not read a member of `this`
    const std::shared_ptr<bool> alive = alive_;

    start_load(services_.jobs.io(
        [=, this](std::stop_token stop) {
            if (const auto hook = current_before_checks()) {
                hook(requested, stop);
            }
            fs::path target = requested;
            std::optional<fs::path> sel = select;
            std::error_code ec;
            if (nearest_existing) {
                while (!target.empty() && !fs::is_directory(target, ec)) {
                    fs::path parent = target.parent_path();
                    target = parent == target ? fs::path() : parent;
                }
                if (target.empty()) {
                    throw std::runtime_error("The folder does not exist");
                }
            } else if (may_be_file && requested.has_parent_path() && requested.parent_path() != requested &&
                       fs::is_regular_file(requested, ec)) {
                sel = requested;
                target = requested.parent_path();
            }
            // watched before it is listed: a change in between is caught, not lost
            if (watching) {
                w->attach(watcher->watch(target, [this, w, alive] {
                    if (*alive) {
                        watch_reported(w);
                    }
                }));
            }
            const auto start = std::chrono::steady_clock::now();
            listing::Result r = listing::list(target, stop);
            if (r.cancelled) {
                throw Cancelled{};
            }
            if (r.error) {
                throw std::runtime_error(describe(r.error));
            }
            last_list->store(
                std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start)
                    .count());
            if (const auto hook = current_hook()) {
                hook(target, stop);
            }
            check_cancelled(stop);
            return Listing{target, sel, std::move(r.entries)};
        },
        [=, this](Listing listing) {
            if (!generation_.is_current(gen)) {
                w->close();
                return;
            }
            navigating_ = false;
            close_watch();
            watch_ = w;
            next_watch_.reset();
            const fs::path target = listing.dir;
            const std::optional<fs::path> select_after = listing.select ? listing.select
                                                         : previous && target == previous->parent_path() ? previous
                                                                                                         : std::nullopt;
            const bool changed = target != current_dir_;
            current_dir_ = target;
            if (record) {
                history_.push(target);
            } else {
                history_.step(history_step);
            }
            note_.clear();
            if (changed) {
                filter_->clear();
                directory_changed();
            }
            table_->stop_typing();
            model_.set_entries(std::move(listing.entries));
            if (select_after) {
                table_->restore_selection({*select_after}, true);
            } else {
                table_->selectionModel()->clearSelection();
                if (model_.rowCount() > 0) {
                    table_->focus_row(0);
                    table_->scrollToTop();
                }
            }
            update_status();
            emit history_changed();
            emit navigated(this);
            if (w->changed) {
                request_refresh();  // changed while it was listed
            }
        },
        [=, this](const std::string& message) {
            w->close();
            if (!generation_.is_current(gen)) {
                return;
            }
            navigating_ = false;
            next_watch_.reset();
            if (!previous) {
                // the very first folder is unreadable: start on the home folder instead
                const fs::path home = os::home();
                if (requested != home) {
                    go(home, std::nullopt, true, 0, false, false);
                    return;
                }
            }
            if (nearest_existing) {
                note_.clear();
                update_status();
                return;  // nothing above the vanished folder exists either; keep showing what we have
            }
            note_ = qstr("The folder can't be opened: " + fs_util::to_utf8(requested) + " (" + message + ")");
            update_status();
        }));
}

void FileTab::directory_changed() {
    address_->set_path(current_dir_);
    free_space_ = -1;
    const fs::path watched = current_dir_;
    space_job_.cancel();
    space_job_ = services_.jobs.io(
        [watched](std::stop_token) {
            std::error_code ec;
            const auto info = fs::space(watched, ec);
            return ec ? static_cast<std::int64_t>(-1) : static_cast<std::int64_t>(info.available);
        },
        [this, watched](std::int64_t free) {
            if (watched == current_dir_) {
                free_space_ = free;
                update_status();
            }
        });
}

// ---- refreshing ----

void FileTab::refresh() {
    if (current_dir_.empty() || navigating_) {
        return;  // a navigation in flight lists its folder fresh anyway; don't drop it
    }
    refresh_pending_ = false;
    const fs::path dir = current_dir_;
    std::vector<fs::path> keep = selected_paths();
    const auto gen = generation_.next();
    refreshing_ = true;
    auto last_list = last_list_ms_;
    start_load(services_.jobs.io(
        [dir, last_list](std::stop_token stop) {
            const auto start = std::chrono::steady_clock::now();
            listing::Result r = listing::list(dir, stop);
            if (r.cancelled) {
                throw Cancelled{};
            }
            if (r.error) {
                throw std::runtime_error(describe(r.error));
            }
            last_list->store(
                std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start)
                    .count());
            if (const auto hook = current_hook()) {
                hook(dir, stop);
            }
            check_cancelled(stop);
            return std::move(r.entries);
        },
        [this, gen, dir, keep = std::move(keep)](std::vector<FileEntry> entries) {
            finish_refresh();
            if (!generation_.is_current(gen)) {
                return;
            }
            std::set<fs::path> before;
            for (const FileEntry& e : model_.master()) {
                if (e.is_directory()) {
                    before.insert(e.path());
                }
            }
            std::set<fs::path> after;
            for (const FileEntry& e : entries) {
                if (e.is_directory()) {
                    after.insert(e.path());
                }
            }
            model_.set_entries(std::move(entries));
            table_->restore_selection(keep, false);
            update_status();
            if (before != after) {
                emit folders_changed(dir);
            }
        },
        [this, gen, dir](const std::string&) {
            finish_refresh();
            if (!generation_.is_current(gen)) {
                return;
            }
            // the folder is gone: go to its nearest existing parent (found in the background)
            go(dir, std::nullopt, true, 0, false, true);
        }));
}

void FileTab::refresh(const fs::path& select) {
    if (current_dir_.empty() || navigating_) {
        return;
    }
    const fs::path dir = current_dir_;
    const auto gen = generation_.next();
    refreshing_ = true;
    auto last_list = last_list_ms_;
    start_load(services_.jobs.io(
        [dir, last_list](std::stop_token stop) {
            listing::Result r = listing::list(dir, stop);
            if (r.cancelled) {
                throw Cancelled{};
            }
            if (r.error) {
                throw std::runtime_error(describe(r.error));
            }
            static_cast<void>(last_list);
            return std::move(r.entries);
        },
        [this, gen, select](std::vector<FileEntry> entries) {
            finish_refresh();
            if (!generation_.is_current(gen)) {
                return;
            }
            model_.set_entries(std::move(entries));
            table_->restore_selection({select}, true);
            update_status();
        },
        [this, gen, dir](const std::string&) {
            finish_refresh();
            if (generation_.is_current(gen)) {
                go(dir, std::nullopt, true, 0, false, true);
            }
        }));
}

void FileTab::request_refresh() {
    if (refreshing_) {
        refresh_pending_ = true;
        return;
    }
    refresh();
}

void FileTab::finish_refresh() {
    refreshing_ = false;
    if (refresh_pending_) {
        // listing again at once would re-list a big folder continuously under heavy writes
        const long long delay = std::max<long long>(250, 2 * last_list_ms_->load());
        QTimer::singleShot(static_cast<int>(delay), this, [this] {
            if (refresh_pending_ && !refreshing_) {
                refresh_pending_ = false;
                request_refresh();
            }
        });
    }
}

void FileTab::watch_reported(const std::shared_ptr<WatchSlot>& w) {
    if (w == watch_) {
        request_refresh();
    } else if (w == next_watch_) {
        w->changed = true;
    }
}

void FileTab::stop_watching() {
    close_watch();
    if (next_watch_) {
        next_watch_->close();
    }
}

void FileTab::close_watch() {
    if (watch_) {
        watch_->close();
        watch_.reset();
    }
}

// ---- view ----

void FileTab::update_predicate() {
    table_->keep_selection([this] {
        model_.set_view(show_hidden_(), utf8(filter_->text()), table_->sort().key(), table_->sort().ascending);
    });
    update_status();
}

void FileTab::update_status() {
    if (!note_.isEmpty()) {
        status_->setText(note_);
        return;
    }
    list_status::Counts counts;
    counts.shown = model_.shown_count();
    counts.all = model_.all_count();
    counts.filtering = !filter_->text().trimmed().isEmpty();
    const std::vector<FileEntry> sel = table_->selected_entries();
    counts.selected = sel.size();
    for (const FileEntry& e : sel) {
        if (!e.is_directory() && e.size() > 0) {
            counts.selected_bytes += e.size();
        }
    }
    counts.free = free_space_;
    status_->setText(qstr(list_status::text(counts)));
}

void FileTab::select_all() {
    table_->stop_typing();
    table_->selectAll();
}

void FileTab::focus_table() {
    table_->setFocus();
    if (table_->focused_row() < 0 && model_.rowCount() > 0) {
        table_->focus_row(0);
    }
}

void FileTab::focus_filter() {
    filter_->setFocus();
    filter_->selectAll();
}

bool FileTab::eventFilter(QObject* watched, QEvent* event) {
    if (watched == filter_ && event->type() == QEvent::KeyPress) {
        const int key = static_cast<QKeyEvent*>(event)->key();
        if (key == Qt::Key_Escape) {
            filter_->clear();
            focus_table();
            return true;
        }
        if (key == Qt::Key_Return || key == Qt::Key_Enter || key == Qt::Key_Down) {
            focus_table();
            return true;
        }
    }
    return QWidget::eventFilter(watched, event);
}

}  // namespace fileem::ui
