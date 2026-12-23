#include "ui/file_tab.h"

#include <QActionGroup>
#include <QApplication>
#include <QEvent>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QPointer>
#include <QTimer>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdlib>

#include "core/address.h"
#include "core/formats.h"
#include "core/fs_util.h"
#include "core/list_status.h"
#include "core/listing.h"
#include "core/os.h"
#include "ui/context_menu.h"
#include "ui/menu_model.h"
#include "ui/qt_text.h"
#include "ui/mdi.h"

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
    filter_->addAction(mdi::icon("mdi2m-magnify", "icon-text"), QLineEdit::LeadingPosition);
    {
        // three times 70% of a default text field, then 35% narrower: 136.5%
        QLineEdit probe;
        probe.ensurePolished();
        filter_->setFixedWidth(static_cast<int>(std::lround(probe.sizeHint().width() * 1.365)));
    }
    filter_->installEventFilter(this);
    status_ = new QLabel(this);
    status_->setObjectName(QStringLiteral("status-label"));
    status_->setContentsMargins(6, 2, 6, 2);
    status_->setTextInteractionFlags(Qt::NoTextInteraction);
    status_->setTextFormat(Qt::PlainText);  // notes name files: "<b>x</b>" is a name, not markup
    stack_ = new QStackedWidget(this);
    stack_->addWidget(table_);

    view_button_ = make_menu_button(QStringLiteral("View (Ctrl+Shift+1\u20268, Ctrl+wheel)"), QStringLiteral("view-button"));
    sort_button_ = make_menu_button(QStringLiteral("Sort by"), QStringLiteral("sort-button"));
    for (QToolButton* b : {view_button_, sort_button_}) {
        auto* m = new QMenu(b);
        b->setMenu(m);
        connect(m, &QMenu::aboutToHide, this, [this] {
            QTimer::singleShot(0, this, [this] { focus_table(); });
        });
    }
    connect(view_button_->menu(), &QMenu::aboutToShow, this, [this] { view_menu(); });
    connect(sort_button_->menu(), &QMenu::aboutToShow, this, [this] { sort_menu(); });
    view_menu();
    sort_menu();

    smaller_ = new QToolButton(this);
    smaller_->setObjectName(QStringLiteral("size-smaller"));
    smaller_->setToolTip(QStringLiteral("Smaller items (Ctrl+\u2212)"));
    smaller_->setIcon(mdi::icon("mdi2m-magnify-minus-outline"));
    smaller_->setProperty("icon-id", mdi::id("mdi2m-magnify-minus-outline"));
    bigger_ = new QToolButton(this);
    bigger_->setObjectName(QStringLiteral("size-bigger"));
    bigger_->setToolTip(QStringLiteral("Bigger items (Ctrl++)"));
    bigger_->setIcon(mdi::icon("mdi2m-magnify-plus-outline"));
    bigger_->setProperty("icon-id", mdi::id("mdi2m-magnify-plus-outline"));
    for (QToolButton* b : {smaller_, bigger_}) {
        b->setAutoRaise(true);
        b->setFocusPolicy(Qt::NoFocus);
    }
    slider_ = new QSlider(Qt::Horizontal, this);
    slider_->setObjectName(QStringLiteral("size-slider"));
    slider_->setRange(-1000, 1000);
    slider_->setTickPosition(QSlider::TicksBelow);
    slider_->setTickInterval(1000);  // a tick in the middle: the default size
    slider_->setFocusPolicy(Qt::NoFocus);
    slider_->setFixedWidth(110);
    slider_->setToolTip(QStringLiteral("Item size (middle: default)"));
    slider_->installEventFilter(this);  // a double-click goes back to the default size
    connect(smaller_, &QToolButton::clicked, this, [this] { resize_items(-1); });
    connect(bigger_, &QToolButton::clicked, this, [this] { resize_items(+1); });
    connect(slider_, &QSlider::valueChanged, this, [this](int value) {
        if (updating_slider_) {
            return;
        }
        const double p = std::abs(value) < 40 ? 0 : value / 1000.0;  // snaps to the middle
        set_item_size(view::steps_for_slider(mode_, p));
    });
    table_->viewport()->installEventFilter(this);  // Ctrl+wheel steps through the views

    auto* top = new QHBoxLayout;
    top->setContentsMargins(6, 6, 6, 6);
    top->setSpacing(6);
    top->addWidget(address_, 1);
    top->addWidget(filter_);  // left of the view and sort buttons 
    top->addWidget(view_button_);
    top->addWidget(sort_button_);
    auto* bottom = new QHBoxLayout;
    bottom->setContentsMargins(0, 0, 0, 0);
    bottom->setSpacing(2);
    bottom->addWidget(status_, 1);
    bottom->addWidget(smaller_);
    bottom->addWidget(slider_);
    bottom->addWidget(bigger_);
    auto* status_bar = new QWidget(this);
    status_bar->setObjectName(QStringLiteral("status-bar"));
    status_bar->setLayout(bottom);
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    layout->addLayout(top);
    layout->addWidget(stack_, 1);
    layout->addWidget(status_bar);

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
    connect(table_, &FileTable::sort_changed, this, [this] {
        update_predicate();
        update_sort_button();
    });
    connect(table_->selectionModel(), &QItemSelectionModel::selectionChanged, this, [this] {
        update_status();
        emit selection_changed();
    });
    // the focus moves the preview too; a new listing clears the selection without a selection signal
    connect(table_->selectionModel(), &QItemSelectionModel::currentChanged, this, [this] { emit selection_changed(); });
    connect(&model_, &QAbstractItemModel::modelReset, this, [this] {
        update_status();
        emit selection_changed();
    });

    update_predicate();
    update_view_button();
    update_sort_button();
    update_size_buttons();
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
    // not the watcher itself: at exit it is destroyed before the jobs end, and this job may still be in a slow stat
    const platform::WatchRegistrar watcher = services_.watcher.registrar();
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
                w->attach(watcher.watch(target, [this, w, alive] {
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
            table_->stop_marking();  // another folder: arrows select again
            model_.set_entries(std::move(listing.entries));
            if (select_after) {
                restore_selection({*select_after}, true);
            } else {
                table_->selectionModel()->clearSelection();
                if (model_.rowCount() > 0) {
                    table_->focus_row(0);
                    table_->scrollToTop();
                    if (grid_ != nullptr) {
                        grid_->scroll_to_start();
                    }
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
            restore_selection(keep, false);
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
            restore_selection({select}, true);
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

void FileTab::restore_selection(const std::vector<fs::path>& paths, bool scroll) {
    table_->restore_selection(paths, scroll);
    if (scroll) {
        ensure_visible(table_->focused_row());
    }
}

fs::path FileTab::select_next(const fs::path& file, const std::function<bool(const FileEntry&)>& wanted) {
    if (selected_paths() != std::vector<fs::path>{file}) {
        return {};
    }
    const int rows = model_.rowCount();
    for (int row = table_->focused_row() + 1; row < rows; ++row) {
        if (wanted(model_.entry(row))) {
            table_->select_only(row);
            ensure_visible(row);
            return model_.entry(row).path();
        }
    }
    return {};
}

void FileTab::select_all() {
    table_->stop_typing();
    table_->stop_marking();
    table_->selectAll();
}

std::optional<FileEntry> FileTab::preview_entry() const {
    const int focus = table_->focused_row();
    if (focus >= 0 && focus < model_.rowCount() &&
        table_->selectionModel()->isRowSelected(focus, QModelIndex())) {
        return model_.entry(focus);
    }
    const std::vector<FileEntry> selected = table_->selected_entries();
    if (selected.empty()) {
        return std::nullopt;
    }
    return selected.front();
}

void FileTab::focus_table() {
    view()->setFocus();
    if (table_->focused_row() < 0 && model_.rowCount() > 0) {
        table_->focus_row(0);
    }
}

// ---- views, sizes, the bar's buttons ----

QWidget* FileTab::view() const {
    return mode_ == view::Mode::Details || grid_ == nullptr ? static_cast<QWidget*>(table_) : grid_;
}

bool FileTab::is_list_widget(const QWidget* w) const {
    return w != nullptr && (table_->isAncestorOf(w) || w == table_ || (grid_ != nullptr && (grid_->isAncestorOf(w) || w == grid_)));
}

QMenu* FileTab::context_menu() const {
    if (grid_ != nullptr && grid_->context_menu() != nullptr) {
        return grid_->context_menu();
    }
    return table_->context_menu();
}

void FileTab::set_menu_provider(std::function<QMenu*()> provider) {
    table_->set_menu_provider(provider);
    menu_provider_ = std::move(provider);
    if (grid_ != nullptr) {
        grid_->set_menu_provider(menu_provider_);
    }
}

void FileTab::ensure_visible(int row) {
    if (row < 0) {
        return;
    }
    if (mode_ == view::Mode::Details || grid_ == nullptr) {
        table_->ensure_visible(row);
    } else {
        grid_->ensure_visible(row);
    }
}

FileGrid& FileTab::ensure_grid() {
    if (grid_ == nullptr) {
        grid_ = new FileGrid(*table_, services_.thumbnails, stack_);
        stack_->addWidget(grid_);
        grid_->setGeometry(stack_->rect());
        grid_->set_drop_handling([this] { return current_dir_; },
                                 [this](const std::vector<fs::path>& files, const fs::path& target) {
                                     if (services_.drop) {
                                         services_.drop(files, target);
                                     }
                                 });
        if (menu_provider_) {
            grid_->set_menu_provider(menu_provider_);
        }
        connect(grid_, &FileGrid::open_requested, this, &FileTab::open_requested);
        grid_->installEventFilter(this);  // Ctrl+wheel steps through the views
    }
    return *grid_;
}

void FileTab::set_view_mode(view::Mode mode) {
    if (mode == mode_) {
        return;
    }
    const bool had_focus = view()->hasFocus();
    mode_ = mode;
    if (mode == view::Mode::Details) {
        stack_->setCurrentWidget(table_);
    } else {
        FileGrid& g = ensure_grid();
        g.setGeometry(stack_->rect());
        g.set_mode(mode);
        g.set_size_steps(sizes_.get(mode));
        stack_->setCurrentWidget(&g);
    }
    update_size_buttons();
    update_view_button();
    if (had_focus) {
        focus_table();
    }
    const int lead = table_->focused_row();
    if (lead >= 0) {
        ensure_visible(lead);
        QPointer<FileTab> self(this);
        QTimer::singleShot(0, this, [self, lead] {
            if (self) {
                self->ensure_visible(lead);
            }
        });
    }
}

void FileTab::set_size_steps(const std::string& state) {
    sizes_ = view::SizeSteps::restore(state);
    if (grid_ != nullptr && mode_ != view::Mode::Details) {
        grid_->set_size_steps(sizes_.get(mode_));
    }
    update_size_buttons();
}

void FileTab::resize_items(int direction) {
    if (can_resize_items(direction)) {
        set_item_size(view::clamp_steps(mode_, sizes_.get(mode_) + (direction > 0 ? 1 : -1)));
    }
}

void FileTab::set_item_size(double steps) {
    if (!view::resizable(mode_) || grid_ == nullptr) {
        return;
    }
    sizes_.set(mode_, steps);
    grid_->set_size_steps(sizes_.get(mode_));
    update_size_buttons();
}

void FileTab::update_size_buttons() {
    const bool show = view::resizable(mode_);
    for (QWidget* w : {static_cast<QWidget*>(smaller_), static_cast<QWidget*>(slider_), static_cast<QWidget*>(bigger_)}) {
        w->setVisible(show);
    }
    smaller_->setEnabled(can_resize_items(-1));
    bigger_->setEnabled(can_resize_items(+1));
    updating_slider_ = true;
    slider_->setValue(static_cast<int>(std::lround(view::slider_for_steps(mode_, sizes_.get(mode_)) * 1000)));
    updating_slider_ = false;
}

QToolButton* FileTab::make_menu_button(const QString& tip, const QString& object_name) {
    auto* b = new QToolButton(this);
    b->setObjectName(object_name);
    b->setToolTip(tip);
    b->setPopupMode(QToolButton::InstantPopup);
    b->setAutoRaise(true);
    b->setFocusPolicy(Qt::NoFocus);
    return b;
}

void FileTab::update_view_button() {
    view_button_->setIcon(mdi::icon_named(view::info(mode_).icon));
    view_button_->setProperty("icon-id", QString::fromLatin1(view::info(mode_).icon));
}

void FileTab::update_sort_button() {
    const columns::Sort& sort = table_->sort();
    const mdi::Name icon = sort.ascending ? mdi::Name("mdi2s-sort-ascending") : mdi::Name("mdi2s-sort-descending");
    sort_button_->setIcon(mdi::icon(icon));
    sort_button_->setProperty("icon-id", mdi::id(icon));
    sort_button_->setToolTip(
        sort.column ? qstr(std::string("Sort by ") + columns::info(*sort.column).title +
                           (sort.ascending ? ", ascending" : ", descending"))
                    : QStringLiteral("Sort by"));
}

QMenu* FileTab::view_menu() {
    QMenu* menu = view_button_->menu();
    menu->clear();
    QPointer<FileTab> self(this);
    fill_menu(menu, menu::view_items(view_id()), [self](const std::string& id) {
        if (self && id.rfind("view:", 0) == 0) {
            self->set_view_id(id.substr(5));
        }
    });
    return menu;
}

QMenu* FileTab::sort_menu() {
    QMenu* menu = sort_button_->menu();
    menu->clear();
    const columns::Sort& sort = table_->sort();
    QPointer<FileTab> self(this);
    fill_menu(menu, menu::sort_items(sort.column ? columns::info(*sort.column).id : "", sort.ascending),
              [self](const std::string& id) {
                  if (self) {
                      self->run_sort_command(id);
                  }
              });
    return menu;
}

void FileTab::run_sort_command(const std::string& id) {
    const columns::Sort& now = table_->sort();
    if (id.rfind("sort:", 0) == 0) {
        if (const auto c = columns::from_id(id.substr(5))) {
            table_->sort_by(*c, now.ascending);
        }
    } else if (id == "sort-ascending" || id == "sort-descending") {
        table_->sort_by(now.column.value_or(columns::Column::Name), id == "sort-ascending");
    }
}

void FileTab::focus_filter() {
    filter_->setFocus();
    filter_->selectAll();
}

bool FileTab::eventFilter(QObject* watched, QEvent* event) {
    if (event->type() == QEvent::Wheel && (watched == table_->viewport() || watched == grid_)) {
        auto* wheel = static_cast<QWheelEvent*>(event);
        if ((wheel->modifiers() & Qt::ControlModifier) && wheel->angleDelta().y() != 0) {
            wheel_zoom_ += wheel->angleDelta().y();
            if (std::abs(wheel_zoom_) >= 40) {
                set_view_mode(view::step(mode_, wheel_zoom_ > 0 ? -1 : 1));  // up: bigger, toward Extra large icons
                wheel_zoom_ = 0;
            }
            return true;
        }
    }
    if (watched == slider_ && event->type() == QEvent::MouseButtonDblClick) {
        set_item_size(0);  // back to the default size
        return true;
    }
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
