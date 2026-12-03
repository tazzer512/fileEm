#include "ui/search_window.h"

#include <QAbstractItemView>
#include <QApplication>
#include <QCloseEvent>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMenu>
#include <QPointer>
#include <QStyle>
#include <QStyledItemDelegate>
#include <QToolButton>
#include <QVBoxLayout>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <mutex>
#include <set>
#include <system_error>

#include "core/file_search.h"
#include "core/formats.h"
#include "core/fs_util.h"
#include "ui/context_menu.h"
#include "ui/dialogs.h"
#include "ui/file_tab.h"
#include "ui/keep_above.h"
#include "ui/main_window.h"
#include "ui/menu_model.h"
#include "ui/qt_text.h"
#include "ui/services.h"
#include "ui/mdi.h"

namespace fileem::ui {

namespace fs = std::filesystem;
namespace sr = search_results;

namespace {

sr::Column column_at(int section) {
    return static_cast<sr::Column>(section);
}

bool exists_nofollow(const fs::path& p) {
    std::error_code ec;
    return fs::exists(fs::symlink_status(p, ec));
}

/// The Folder column elides at the front: the end of a long path says the most.
class LeadingElide : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;

protected:
    void initStyleOption(QStyleOptionViewItem* option, const QModelIndex& index) const override {
        QStyledItemDelegate::initStyleOption(option, index);
        option->textElideMode = Qt::ElideLeft;
    }
};

SearchWindow::Pace g_pace;  // set by tests only, before a search starts (UI thread)

}  // namespace

void SearchWindow::set_pace_for_tests(Pace pace) {
    g_pace = std::move(pace);
}

// ---- the model ----

int SearchResultsModel::rowCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : static_cast<int>(rows_.size());
}

int SearchResultsModel::columnCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : sr::kColumnCount;
}

QVariant SearchResultsModel::data(const QModelIndex& index, int role) const {
    if (!index.isValid() || index.row() >= rowCount()) {
        return {};
    }
    const sr::Row& r = row(index.row());
    const FileEntry& e = r.entry;
    const sr::Column column = column_at(index.column());
    const auto text = [&]() -> QString {
        // a view shows its text as it is: no mnemonic escaping ("Tom & Jerry.txt", not "Tom && Jerry.txt")
        switch (column) {
            case sr::Column::Name:
                return qstr(e.name());
            case sr::Column::Folder:
                return qstr(r.folder);
            case sr::Column::Size:
                return e.is_directory() ? QString() : qstr(formats::size(e.size()));
            case sr::Column::Type:
                return qstr(e.type());
            case sr::Column::Modified:
                return qstr(formats::date(e.modified()));
        }
        return {};
    };
    switch (role) {
        case Qt::DisplayRole:
            return text();
        case Qt::ToolTipRole:
            return plain_tooltip(text());  // a name like "<img src=x>" is not HTML
        case Qt::DecorationRole:
            if (column == sr::Column::Name) {
                return mdi::for_category(e.category(), e.is_directory() && e.is_symlink());
            }
            return {};
        case Qt::TextAlignmentRole:
            return column == sr::Column::Size ? QVariant(static_cast<int>(Qt::AlignRight | Qt::AlignVCenter))
                                              : QVariant(static_cast<int>(Qt::AlignLeft | Qt::AlignVCenter));
        default:
            return {};
    }
}

QVariant SearchResultsModel::headerData(int section, Qt::Orientation orientation, int role) const {
    if (orientation != Qt::Horizontal || section < 0 || section >= sr::kColumnCount) {
        return {};
    }
    if (role == Qt::DisplayRole) {
        return QString::fromUtf8(sr::title(column_at(section)));
    }
    if (role == Qt::TextAlignmentRole && column_at(section) == sr::Column::Size) {
        return static_cast<int>(Qt::AlignRight | Qt::AlignVCenter);
    }
    return {};
}

void SearchResultsModel::clear() {
    if (rows_.empty()) {
        return;
    }
    beginResetModel();
    rows_.clear();
    endResetModel();
}

void SearchResultsModel::append(std::vector<FileEntry> batch) {
    if (batch.empty()) {
        return;
    }
    const int first = rowCount();
    beginInsertRows({}, first, first + static_cast<int>(batch.size()) - 1);
    rows_.reserve(rows_.size() + batch.size());
    for (FileEntry& e : batch) {
        rows_.emplace_back(root_, std::move(e));
    }
    endInsertRows();
}

bool SearchResultsModel::replace(const fs::path& old_path, FileEntry entry) {
    for (std::size_t i = 0; i < rows_.size(); ++i) {
        if (rows_[i].entry.path() == old_path) {
            rows_[i] = sr::Row(root_, std::move(entry));
            const int row = static_cast<int>(i);
            emit dataChanged(index(row, 0), index(row, sr::kColumnCount - 1));
            return true;
        }
    }
    return false;
}

std::size_t SearchResultsModel::remove(const std::vector<fs::path>& gone) {
    const std::set<fs::path> set(gone.begin(), gone.end());
    std::size_t removed = 0;
    // from the end, in runs, so the rows above keep their numbers
    for (int row = rowCount() - 1; row >= 0;) {
        if (set.count(at(row).path()) == 0) {
            --row;
            continue;
        }
        int first = row;
        while (first > 0 && set.count(at(first - 1).path()) != 0) {
            --first;
        }
        beginRemoveRows({}, first, row);
        rows_.erase(rows_.begin() + first, rows_.begin() + row + 1);
        endRemoveRows();
        removed += static_cast<std::size_t>(row - first + 1);
        row = first - 1;
    }
    return removed;
}

bool SearchSortModel::lessThan(const QModelIndex& left, const QModelIndex& right) const {
    const auto* m = static_cast<const SearchResultsModel*>(sourceModel());
    return sr::less(column_at(left.column()), m->row(left.row()), m->row(right.row()));
}

// ---- the pattern box ----

PatternBox::PatternBox(SearchHistory& history, QWidget* parent) : QComboBox(parent), history_(history) {
    setEditable(true);
    setInsertPolicy(QComboBox::NoInsert);
    setMaxVisibleItems(static_cast<int>(SearchHistory::kMax));
    reload();
    lineEdit()->clear();
}

void PatternBox::reload() {
    const QString typed = lineEdit()->text();
    const QSignalBlocker block(this);
    clear();
    for (const std::string& p : history_.items()) {
        addItem(qstr(p));  // list items and the edit text have no mnemonics
    }
    setCurrentIndex(-1);
    lineEdit()->setText(typed);
}

void PatternBox::showPopup() {
    reload();
    QComboBox::showPopup();
}

// ---- the window ----

/// One search: its results queue up here until the UI thread takes them. `window` is only read and reset on the UI
/// thread (reset when the window lets the run go), the rest is shared with the searching thread.
struct SearchWindow::Run {
    std::mutex mutex;
    std::vector<FileEntry> found;
    std::atomic<bool> drain_queued{false};
    std::atomic<std::int64_t> folders{0};
    std::atomic<std::int64_t> unreadable{0};
    std::atomic<std::size_t> count{0};
    std::chrono::steady_clock::time_point started = std::chrono::steady_clock::now();
    SearchWindow* window = nullptr;
    JobHandle job;

    std::vector<FileEntry> take() {
        const std::lock_guard lock(mutex);
        return std::exchange(found, {});
    }
};

SearchWindow::SearchWindow(MainWindow& main, Services& services, SearchHistory& history, fs::path root,
                           bool show_hidden)
    : QWidget(nullptr, Qt::Window), main_(main), services_(services), history_(history), root_(std::move(root)) {
    setObjectName(QStringLiteral("search-window"));
    // Not in the main window's hierarchy: a window-modal dialog there would block it. The main window closes it with
    // itself; it never decides when the application quits.
    setAttribute(Qt::WA_QuitOnClose, false);
    setAttribute(Qt::WA_DeleteOnClose);
    setWindowIcon(main.windowIcon());
    new KeepAbove(&main, this);
    setWindowTitle(qstr("Search in " + fs_util::display_name(root_)));
    resize(980, 520);

    pattern_ = new PatternBox(history_, this);
    pattern_->setObjectName(QStringLiteral("search-pattern"));
    pattern_->lineEdit()->setPlaceholderText(
        QStringLiteral("Name or patterns, like *.jpg *.png or a*.* !*.mp3 (! excludes)"));
    pattern_->setToolTip(QStringLiteral("* any text, ? one character. Separate patterns with spaces; ! in front "
                                        "excludes.\nQuotes keep spaces: \"my file*\". Text without wildcards matches "
                                        "anywhere in the name.\nThe arrow (or Alt+Down) lists your last %1 searches.")
                             .arg(SearchHistory::kMax));
    pattern_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    // Enter searches: real key presses arrive at the box (its line edit's focus proxy), which hands them to the
    // line edit directly, past any filter there; events sent to the line edit itself still come there
    pattern_->installEventFilter(this);
    pattern_->lineEdit()->installEventFilter(this);
    // a pattern picked from the list (click, or Enter in the list) searches at once
    connect(pattern_, qOverload<int>(&QComboBox::activated), this,
            [this](int index) { pick(pattern_->itemText(index)); });

    hidden_ = new QCheckBox(QStringLiteral("Hidden files"), this);
    hidden_->setObjectName(QStringLiteral("search-hidden"));
    hidden_->setChecked(show_hidden);
    go_ = new QPushButton(QStringLiteral("Search"), this);
    go_->setObjectName(QStringLiteral("search-go"));
    go_->setAutoDefault(false);
    go_->setIcon(mdi::icon("mdi2m-magnify"));
    connect(go_, &QPushButton::clicked, this, [this] {
        if (running()) {
            stop();
        } else {
            start();
        }
    });

    auto* where = new QLabel(qstr(fs_util::to_utf8(root_)), this);
    where->setObjectName(QStringLiteral("search-root"));
    where->setTextFormat(Qt::PlainText);  // a folder named "<b>x</b>" is a name, not markup
    where->setTextInteractionFlags(Qt::TextSelectableByMouse);

    model_ = new SearchResultsModel(root_, this);
    sorted_ = new SearchSortModel(this);
    sorted_->setSourceModel(model_);
    sorted_->setDynamicSortFilter(true);
    table_ = new QTableView(this);
    table_->setObjectName(QStringLiteral("search-results"));
    table_->setModel(sorted_);
    table_->setSelectionBehavior(QAbstractItemView::SelectRows);
    table_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table_->setShowGrid(false);
    table_->setWordWrap(false);
    table_->verticalHeader()->hide();
    table_->verticalHeader()->setDefaultSectionSize(table_->fontMetrics().height() + 8);
    table_->horizontalHeader()->setSectionsMovable(false);
    table_->horizontalHeader()->setHighlightSections(false);
    table_->horizontalHeader()->setStretchLastSection(true);
    for (int c = 0; c < sr::kColumnCount; ++c) {
        table_->setColumnWidth(c, sr::default_width(column_at(c)));
    }
    table_->setItemDelegateForColumn(static_cast<int>(sr::Column::Folder), new LeadingElide(table_));
    // unsorted until a header is clicked: the results stay in the order they were found
    table_->setSortingEnabled(true);
    table_->horizontalHeader()->setSortIndicator(-1, Qt::AscendingOrder);
    sorted_->sort(-1);
    table_->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(table_, &QWidget::customContextMenuRequested, this, [this](const QPoint& pos) {
        if (QMenu* m = build_menu()) {
            m->popup(table_->viewport()->mapToGlobal(pos));
        }
    });
    connect(table_, &QAbstractItemView::doubleClicked, this, [this](const QModelIndex& index) {
        const QModelIndex source = sorted_->mapToSource(index);
        if (source.isValid()) {
            open(model_->at(source.row()));
        }
    });
    table_->installEventFilter(this);
    placeholder_ = new QLabel(QStringLiteral("Type a name or a pattern and press Enter."), table_->viewport());
    placeholder_->setObjectName(QStringLiteral("search-placeholder"));
    placeholder_->setAlignment(Qt::AlignCenter);
    placeholder_->setAttribute(Qt::WA_TransparentForMouseEvents);
    placeholder_->setEnabled(false);  // drawn muted
    table_->viewport()->installEventFilter(this);
    connect(model_, &QAbstractItemModel::rowsInserted, this, [this] { update_placeholder(); });
    connect(model_, &QAbstractItemModel::rowsRemoved, this, [this] { update_placeholder(); });
    connect(model_, &QAbstractItemModel::modelReset, this, [this] { update_placeholder(); });

    status_ = new QLabel(this);
    status_->setObjectName(QStringLiteral("search-status"));
    status_->setTextFormat(Qt::PlainText);

    auto* bar = new QHBoxLayout;
    bar->setSpacing(8);
    bar->addWidget(pattern_, 1);
    bar->addWidget(hidden_);
    bar->addWidget(go_);
    auto* top = new QVBoxLayout;
    top->setContentsMargins(10, 10, 10, 10);
    top->setSpacing(6);
    // Java: the folder-search icon, then the folder
    auto* where_row = new QHBoxLayout;
    where_row->setSpacing(6);
    // a flat button that ignores the mouse: unlike a label's pixmap, its icon is drawn in the theme of the moment
    auto* where_icon = new QToolButton(this);
    where_icon->setObjectName(QStringLiteral("search-root-icon"));
    where_icon->setAutoRaise(true);
    where_icon->setFocusPolicy(Qt::NoFocus);
    where_icon->setAttribute(Qt::WA_TransparentForMouseEvents);
    where_icon->setIcon(mdi::icon("mdi2f-folder-search-outline"));
    where_icon->setProperty("icon-id", mdi::id("mdi2f-folder-search-outline"));
    where_row->addWidget(where_icon);
    where_row->addWidget(where, 1);
    top->addLayout(where_row);
    top->addLayout(bar);
    auto* bottom = new QHBoxLayout;
    bottom->setContentsMargins(10, 4, 10, 4);
    bottom->addWidget(status_, 1);
    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(0);
    outer->addLayout(top);
    outer->addWidget(table_, 1);
    outer->addLayout(bottom);
    update_button();
    update_placeholder();
    pattern_->lineEdit()->setFocus();
}

SearchWindow::~SearchWindow() {
    stop();
    for (JobHandle& job : jobs_) {
        job.cancel();
    }
}

void SearchWindow::closeEvent(QCloseEvent* event) {
    stop();
    QWidget::closeEvent(event);
}

// ---- searching ----

void SearchWindow::start() {
    const std::string text = utf8(pattern_->lineEdit()->text());
    std::optional<file_search::Matcher> match = file_search::matcher(text);
    stop();
    model_->clear();
    if (!match) {
        status_->setText(QStringLiteral("Type a name or a pattern to search for."));
        return;
    }
    history_.add(text);
    auto run = std::make_shared<Run>();
    run->window = this;
    current_ = run;
    status_->setText(QStringLiteral("Searching…"));

    // what the job needs, copied on the UI thread; the job never reads the window
    class Listener : public file_search::Listener {
    public:
        Listener(std::shared_ptr<Run> run, Dispatcher& dispatcher, Pace pace, std::stop_token stop)
            : run_(std::move(run)), dispatcher_(dispatcher), pace_(std::move(pace)), stop_(std::move(stop)) {}
        void found(const FileEntry& entry) override {
            {
                const std::lock_guard lock(run_->mutex);
                run_->found.push_back(entry);
            }
            const std::size_t count = run_->count.fetch_add(1) + 1;
            if (!run_->drain_queued.exchange(true)) {
                dispatcher_.post([weak = std::weak_ptr<Run>(run_)] {
                    if (const std::shared_ptr<Run> r = weak.lock(); r && r->window != nullptr) {
                        r->window->drain(r);
                    }
                });
            }
            if (pace_) {
                pace_(count, stop_);
            }
        }
        void entering(const fs::path&) override { run_->folders.fetch_add(1); }
        void failed(const fs::path&) override { run_->unreadable.fetch_add(1); }
        bool wants_more() override { return run_->count.load() < sr::kMaxResults; }  // finish() tells why it stopped

    private:
        std::shared_ptr<Run> run_;
        Dispatcher& dispatcher_;
        Pace pace_;
        std::stop_token stop_;
    };
    // the jobs' guarded dispatcher: a walk stuck at exit must not post to the window's dead one
    std::shared_ptr<Dispatcher> dispatcher = services_.jobs.dispatcher();
    const fs::path root = root_;
    const bool include_hidden = hidden_->isChecked();
    run->job = services_.jobs.io(
        [run, dispatcher, root, include_hidden, match = *match, pace = g_pace](std::stop_token stop) {
            Listener listener(run, *dispatcher, pace, stop);
            return file_search::search(root, match, include_hidden, listener, stop);
        },
        [this, run](bool complete) { finish(run, complete); },
        [this, run](const std::string& message) {
            if (current_ != run) {
                return;
            }
            drain(run);
            current_ = nullptr;
            run->window = nullptr;
            status_->setText(qstr(sr::failed(root_, message)));
            update_button();
        });
    update_button();
}

void SearchWindow::drain(const std::shared_ptr<Run>& run) {
    run->drain_queued.store(false);
    if (current_ != run) {
        return;
    }
    model_->append(run->take());
    status_->setText(qstr(sr::searching(summary(*run))));
}

std::string SearchWindow::summary(const Run& run) const {
    return sr::summary(static_cast<std::size_t>(model_->rowCount()), run.folders.load());
}

void SearchWindow::finish(const std::shared_ptr<Run>& run, bool complete) {
    if (current_ != run) {
        return;
    }
    drain(run);
    current_ = nullptr;
    run->window = nullptr;
    const auto seconds =
        std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now() - run->started).count();
    status_->setText(qstr(sr::finished(summary(*run), complete, run->count.load(), seconds, run->unreadable.load())));
    update_button();
}

void SearchWindow::stop() {
    const std::shared_ptr<Run> run = current_;
    if (!run) {
        return;
    }
    current_ = nullptr;
    run->window = nullptr;
    run->job.cancel();
    model_->append(run->take());
    status_->setText(qstr(sr::stopped(summary(*run))));
    update_button();
}

void SearchWindow::pick(const QString& pattern) {
    pattern_->hidePopup();
    pattern_->lineEdit()->setText(pattern);
    QPointer<SearchWindow> self(this);
    // after the list's own handling of the click, which may set the field once more
    QMetaObject::invokeMethod(
        this,
        [self, pattern] {
            if (self) {
                self->pattern_->lineEdit()->setText(pattern);
                self->pattern_->lineEdit()->end(false);
                self->start();
            }
        },
        Qt::QueuedConnection);
}

void SearchWindow::update_button() {
    go_->setText(running() ? QStringLiteral("Stop") : QStringLiteral("Search"));
    go_->setIcon(running() ? mdi::icon("mdi2s-stop") : mdi::icon("mdi2m-magnify"));
}

void SearchWindow::update_placeholder() {
    placeholder_->setGeometry(table_->viewport()->rect());
    placeholder_->setVisible(model_->rowCount() == 0);
}

// ---- the results ----

std::vector<FileEntry> SearchWindow::selected_entries() const {
    QModelIndexList rows = table_->selectionModel()->selectedRows();
    std::sort(rows.begin(), rows.end(), [](const QModelIndex& a, const QModelIndex& b) { return a.row() < b.row(); });
    std::vector<FileEntry> out;
    for (const QModelIndex& index : rows) {
        const QModelIndex source = sorted_->mapToSource(index);
        if (source.isValid()) {
            out.push_back(model_->at(source.row()));
        }
    }
    return out;
}

std::vector<fs::path> SearchWindow::selected_paths() const {
    std::vector<fs::path> out;
    for (const FileEntry& e : selected_entries()) {
        out.push_back(e.path());
    }
    return out;
}

void SearchWindow::open(const FileEntry& e) {
    if (e.is_directory()) {
        main_.tab()->navigate_to(e.path());
        focus_main();
    } else {
        QPointer<SearchWindow> self(this);
        const std::string name = e.name();
        main_.open_file(e.path(), [self, name](const std::string& message) {  // a recent file too (C++ only)
            if (self) {
                dialogs::error(self, "Open", "Cannot open " + name + ":\n" + message);
            }
        });
    }
}

void SearchWindow::show_in_folder(const FileEntry& e) {
    main_.tab()->show_item(e.path());
    focus_main();
}

void SearchWindow::focus_main() {
    main_.raise();
    main_.activateWindow();
    main_.tab()->focus_table();
}

void SearchWindow::rename() {
    const std::vector<fs::path> sel = selected_paths();
    if (sel.size() != 1) {
        return;
    }
    QPointer<SearchWindow> self(this);
    main_.rename(
        sel[0],
        [self](const fs::path& src, const fs::path& target) {
            if (self) {
                self->renamed(src, target);
            }
        },
        this);
}

void SearchWindow::renamed(const fs::path& src, const fs::path& target) {
    std::vector<fs::path> affected;
    for (const sr::Row& r : model_->rows()) {
        const FileEntry& e = r.entry;
        if (fs_util::is_same_or_inside(e.path(), src)) {
            affected.push_back(e.path());
        }
    }
    track(services_.jobs.io(
        [affected, src, target](std::stop_token) {
            std::vector<FileEntry> updated;
            for (const fs::path& p : affected) {
                updated.push_back(FileEntry::read(p == src ? target : target / p.lexically_relative(src)));
            }
            return updated;
        },
        [this, affected, target](std::vector<FileEntry> updated) {
            for (std::size_t i = 0; i < affected.size() && i < updated.size(); ++i) {
                model_->replace(affected[i], std::move(updated[i]));
            }
            for (int row = 0; row < sorted_->rowCount(); ++row) {
                const QModelIndex source = sorted_->mapToSource(sorted_->index(row, 0));
                if (model_->at(source.row()).path() == target) {
                    select_rows({row});
                    break;
                }
            }
        }));
}

void SearchWindow::delete_selection(bool permanent) {
    const std::vector<fs::path> paths = selected_paths();
    if (paths.empty()) {
        return;
    }
    QPointer<SearchWindow> self(this);
    main_.delete_paths(paths, permanent, this, [self, paths] {
        if (self) {
            self->remove_gone(paths);
        }
    });
}

void SearchWindow::remove_gone(const std::vector<fs::path>& roots) {
    std::vector<fs::path> candidates;
    for (const sr::Row& row : model_->rows()) {
        const FileEntry& e = row.entry;
        for (const fs::path& r : roots) {
            if (fs_util::is_same_or_inside(e.path(), r)) {
                candidates.push_back(e.path());
                break;
            }
        }
    }
    track(services_.jobs.io(
        [candidates](std::stop_token stop) {
            std::vector<fs::path> gone;
            for (const fs::path& p : candidates) {
                check_cancelled(stop);
                if (!exists_nofollow(p)) {
                    gone.push_back(p);
                }
            }
            return gone;
        },
        [this](const std::vector<fs::path>& gone) {
            if (gone.empty()) {
                return;
            }
            const std::size_t removed = model_->remove(gone);
            if (!running()) {
                status_->setText(qstr(sr::removed(removed, static_cast<std::size_t>(model_->rowCount()))));
            }
        }));
}

void SearchWindow::track(JobHandle job) {
    // finished checks are dropped by the next one
    jobs_.erase(std::remove_if(jobs_.begin(), jobs_.end(), [](const JobHandle& j) { return j.finished(); }),
                jobs_.end());
    jobs_.push_back(std::move(job));
}

QMenu* SearchWindow::build_menu() {
    menu::Environment env;
    env.trash = services_.trash && services_.trash->supported();
    const menu::Items items = menu::search_result_menu(selected_entries().size(), env);
    if (items.empty()) {
        return nullptr;
    }
    QPointer<SearchWindow> self(this);
    return render_menu(this, items, [self](const std::string& id) {
        if (self) {
            self->run_command(id);
        }
    });
}

void SearchWindow::run_command(const std::string& id) {
    const std::vector<FileEntry> sel = selected_entries();
    if (sel.empty()) {
        return;
    }
    std::vector<fs::path> paths;
    for (const FileEntry& e : sel) {
        paths.push_back(e.path());
    }
    if (id == "open") {
        for (const FileEntry& e : sel) {
            open(e);
        }
    } else if (id == "open-containing") {
        show_in_folder(sel[0]);
    } else if (id == "terminal") {
        // a folder opens in itself, a file in its folder (the first selected result, like Open containing folder)
        main_.open_terminal(sel[0].is_directory() ? sel[0].path() : sel[0].path().parent_path());
    } else if (id == "cut" || id == "copy") {
        main_.clipboard_put(paths, id == "cut");
    } else if (id == "rename") {
        rename();
    } else if (id == "trash" || id == "delete") {
        delete_selection(id == "delete");
    } else if (id == "copy-path") {
        main_.copy_paths(paths);
    } else if (id == "properties") {
        main_.show_properties(paths, this, selected_entries());  // the results are listed entries
    }
}

// ---- keys ----

bool SearchWindow::eventFilter(QObject* watched, QEvent* event) {
    if (watched == table_->viewport() && event->type() == QEvent::Resize) {
        update_placeholder();
        return false;
    }
    if (event->type() != QEvent::KeyPress) {
        return QWidget::eventFilter(watched, event);
    }
    auto* e = static_cast<QKeyEvent*>(event);
    if (e->key() == Qt::Key_Escape && e->modifiers() == Qt::NoModifier) {
        if (running()) {
            stop();
        } else {
            close();
        }
        return true;
    }
    if (watched == pattern_ || watched == pattern_->lineEdit()) {
        if ((e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter) && !(e->modifiers() & Qt::AltModifier)) {
            pattern_->hidePopup();
            start();
            return true;
        }
        return false;
    }
    if (watched == table_) {
        return handle_result_key(e);
    }
    return false;
}

void SearchWindow::keyPressEvent(QKeyEvent* event) {
    if (event->key() == Qt::Key_Escape) {
        if (running()) {
            stop();
        } else {
            close();
        }
        event->accept();
        return;
    }
    QWidget::keyPressEvent(event);
}

bool SearchWindow::handle_result_key(QKeyEvent* e) {
    const std::vector<fs::path> paths = selected_paths();
    if (paths.empty()) {
        return false;
    }
    const int key = e->key();
    const bool shortcut = e->modifiers() & Qt::ControlModifier;
    const bool alt = e->modifiers() & Qt::AltModifier;
    const bool shift = e->modifiers() & Qt::ShiftModifier;
    const bool enter = key == Qt::Key_Return || key == Qt::Key_Enter;
    std::function<void()> action;
    if (alt && enter) {
        action = [this, paths] { main_.show_properties(paths, this, selected_entries()); };
    } else if (enter && !shortcut) {
        action = [this] {
            for (const FileEntry& e : selected_entries()) {
                open(e);
            }
        };
    } else if (key == Qt::Key_F2 && paths.size() == 1) {
        action = [this] { rename(); };
    } else if (key == Qt::Key_Delete || key == Qt::Key_F8) {
        action = [this, shift] { delete_selection(shift); };
    } else if (shortcut && !alt && key == Qt::Key_C) {
        action = [this, paths] { main_.clipboard_put(paths, false); };
    } else if (shortcut && !alt && key == Qt::Key_X) {
        action = [this, paths] { main_.clipboard_put(paths, true); };
    }
    if (!action) {
        return false;
    }
    e->accept();
    action();
    return true;
}

// ---- test hooks ----

std::vector<fs::path> SearchWindow::shown_paths() const {
    std::vector<fs::path> out;
    for (int row = 0; row < sorted_->rowCount(); ++row) {
        out.push_back(model_->at(sorted_->mapToSource(sorted_->index(row, 0)).row()).path());
    }
    return out;
}

QString SearchWindow::cell_text(int row, sr::Column column) const {
    return sorted_->index(row, static_cast<int>(column)).data().toString();
}

int SearchWindow::row_of(const std::string& name) const {
    for (int row = 0; row < sorted_->rowCount(); ++row) {
        if (model_->at(sorted_->mapToSource(sorted_->index(row, 0)).row()).name() == name) {
            return row;
        }
    }
    return -1;
}

void SearchWindow::select_rows(const std::vector<int>& rows) {
    QItemSelection selection;
    for (int row : rows) {
        selection.select(sorted_->index(row, 0), sorted_->index(row, sr::kColumnCount - 1));
    }
    table_->selectionModel()->select(selection, QItemSelectionModel::ClearAndSelect);
    if (!rows.empty()) {
        table_->selectionModel()->setCurrentIndex(sorted_->index(rows[0], 0), QItemSelectionModel::NoUpdate);
    }
}

}  // namespace fileem::ui
