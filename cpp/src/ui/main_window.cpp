#include "ui/main_window.h"

#include <QAbstractSpinBox>
#include <QApplication>
#include <QComboBox>
#include <QDialog>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QSessionManager>
#include <QShowEvent>
#include <QTextEdit>
#include <QTimer>
#include <QVBoxLayout>
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <system_error>
#include <utility>

#include "core/file_types.h"
#include "core/fs_util.h"
#include "core/os.h"
#include "core/theme.h"
#include "platform/recent_system.h"
#include "ui/base64_window.h"
#include "ui/bookmarks_window.h"
#include "ui/dialogs.h"
#include "ui/dnd.h"
#include "ui/icon_label.h"
#include "ui/mac_keys.h"
#include "ui/main_window_helpers.h"
#include "ui/mdi.h"
#include "ui/preview_window.h"
#include "ui/properties_window.h"
#include "ui/qt_text.h"
#include "ui/search_window.h"
#include "ui/themes.h"

namespace fileem::ui {

namespace fs = std::filesystem;

namespace {

bool is_text_input(const QWidget* w) {
    if (qobject_cast<const QLineEdit*>(w) || qobject_cast<const QTextEdit*>(w) ||
        qobject_cast<const QPlainTextEdit*>(w) || qobject_cast<const QAbstractSpinBox*>(w)) {
        return true;
    }
    const auto* combo = qobject_cast<const QComboBox*>(w);
    return combo != nullptr && combo->isEditable();
}

/// A text input that takes typing now: Tab belongs to it (a read-only text, like the preview's when not editing, doesn't).
bool editable_text(const QWidget* w) {
    if (const auto* line = qobject_cast<const QLineEdit*>(w)) {
        return !line->isReadOnly();
    }
    if (const auto* edit = qobject_cast<const QTextEdit*>(w)) {
        return !edit->isReadOnly();
    }
    if (const auto* plain = qobject_cast<const QPlainTextEdit*>(w)) {
        return !plain->isReadOnly();
    }
    return is_text_input(w);
}

bool inside(const QWidget* w, const QWidget* container) {
    return w != nullptr && container != nullptr && (w == container || container->isAncestorOf(w));
}

/// The system's way to eject: the drive's partitions from the mount table, udisks/gio/umount or Explorer's verb.
class SystemEjector final : public DriveEjector {
public:
    std::vector<fs::path> drive(const fs::path& root) override { return platform::volumes::same_drive(root); }
    void eject(const std::vector<fs::path>& roots, const std::stop_token&) override {
        try {
            platform::volumes::make_system_ejector()->eject(roots);
        } catch (const platform::volumes::EjectError& e) {
            throw std::runtime_error(e.what());
        }
    }
};

}  // namespace

MainWindow::MainWindow(std::unique_ptr<Session> session, QWidget* parent) : QMainWindow(parent), ticker_(this) {
    setObjectName(QStringLiteral("main-window"));
    setWindowTitle(QStringLiteral("fileEm"));
    if (!session) {
        session = Session::load();
    }
    services_ = std::make_unique<Services>(std::move(session));
    services_->drop = [this](const std::vector<fs::path>& files, const fs::path& target) { drop(files, target); };
    Session& s = *services_->session;
    bookmarks_ = std::make_unique<Bookmarks>(s);
    search_history_ = std::make_unique<SearchHistory>(s);
    run_history_ = std::make_unique<SearchHistory>(s, "run.history.");
    recent_ = std::make_unique<RecentFiles>(s);

    show_hidden_ = s.get_bool("showHidden", false);
    // the theme the session remembers; every window and dialog gets the app icon
    themes::apply(theme::by_id(s.get("theme.name", "classic")), s.get_bool("theme.dark", false));
    themes::set_application_icon();
    setWindowIcon(themes::app_icon());
    resize(std::max(400, static_cast<int>(s.get_double("window.w", 1100))),
           std::max(300, static_cast<int>(s.get_double("window.h", 700))));
    if (s.get("window.x") && s.get("window.y")) {
        move(static_cast<int>(s.get_double("window.x", 0)), static_cast<int>(s.get_double("window.y", 0)));
    }

    operations_ = new OperationUi(*services_, this);
    const auto hidden = [this] { return show_hidden_; };
    left_ = new ExplorerSide(*services_, hidden, "left");
    right_ = new ExplorerSide(*services_, hidden, "right");
    active_ = left_;
    dual_ = s.get_bool("dual", false);

    sides_ = new QSplitter(Qt::Horizontal);
    sides_->setObjectName(QStringLiteral("main-split"));
    sides_->setChildrenCollapsible(false);
    sides_->addWidget(left_);
    sides_->addWidget(right_);
    sides_->setStretchFactor(0, 1);
    sides_->setStretchFactor(1, 1);
    right_->setVisible(dual_);
    left_->set_active(dual_);
    sides_split_pending_ = dual_;
    sides_->installEventFilter(this);

    auto* central = new QWidget;
    auto* column = new QVBoxLayout(central);
    column->setContentsMargins(0, 0, 0, 0);
    column->setSpacing(0);
    // the sides, and the preview on their right while it is docked
    outer_ = new QSplitter(Qt::Horizontal);
    outer_->setObjectName(QStringLiteral("outer-split"));
    outer_->setChildrenCollapsible(false);
    outer_->addWidget(sides_);
    outer_->setStretchFactor(0, 1);
    outer_->installEventFilter(this);
    column->addWidget(outer_, 1);
    function_bar_ = build_function_bar();
    column->addWidget(function_bar_);
    setCentralWidget(central);
    setMinimumSize(640, 400);
    build_toolbar();

    PreviewWindow::DockHost host;
    host.show_docked = [this](QWidget* pane) { show_docked_preview(pane); };
    host.hide_docked = [this](QWidget* pane) { hide_docked_preview(pane); };
    host.focus_main = [this] {
        activateWindow();  // the widget that had the focus keeps it: the keys go on driving the list
    };
    host.forward_key = [this](QKeyEvent* e) {
        QWidget* view = tab() != nullptr ? tab()->view() : nullptr;
        // a window-modal dialog on the main window blocks the list; the unblocked preview must not reach under it
        if (view == nullptr || QApplication::activeModalWidget() != nullptr) {
            return false;
        }
        activateWindow();
        if (handle_key(e, view)) {  // the window's own shortcuts: Enter, Delete, F2, Ctrl+C ...
            return true;
        }
        QKeyEvent copy(e->type(), e->key(), e->modifiers(), e->text(), e->isAutoRepeat(), e->count());
        return QCoreApplication::sendEvent(view, &copy);
    };
    host.extract_entries = [this](const fs::path& archive, const std::vector<std::string>& entries,
                                  const fs::path& target) { extract_entries(archive, entries, target); };
    host.next_tune = [this](const fs::path& file) {
        FileTab* t = tab();
        return t != nullptr ? t->select_next(file, [](const FileEntry& e) {
            return !e.is_directory() && file_types::is_sid(e.extension());
        }) : fs::path();
    };
    preview_ = std::make_unique<PreviewWindow>(*services_, this, std::move(host));
    connect(preview_.get(), &PreviewWindow::enabled_changed, this, [this](bool on) {
        if (QAction* a = toolbar_action(QStringLiteral("preview"))) {
            a->setChecked(on);
        }
    });

    for (ExplorerSide* side : {left_, right_}) {
        // a recent file in the tree: picked, it is previewed (the tab stays put); double-click or Enter opens it
        connect(&side->tree(), &FolderTree::recent_picked, this, [this, side](const fs::path& file) {
            set_active_side(side);
            preview_recent(side, file);
        });
        connect(&side->tree(), &FolderTree::open_file_requested, this, [this, side](const fs::path& file) {
            set_active_side(side);
            open_file(file, [this, file](const std::string& m) {
                dialogs::error(this, "Open", "Cannot open " + fs_util::to_utf8(file.filename()) + ":\n" + m);
            });
        });
        side->set_menus([this](FileTab* t) { return build_file_menu(t); },
                        [this, side](TreeNode* n) { return build_tree_menu(side, n); });
        connect(side, &ExplorerSide::tab_navigated, this, [this, side](FileTab*) {
            if (side == active_) {
                update_toolbar();
            }
        });
        connect(side, &ExplorerSide::tab_history_changed, this, [this, side](FileTab*) {
            if (side == active_) {
                update_toolbar();
            }
        });
        connect(side, &ExplorerSide::active_tab_changed, this, [this, side](FileTab*) {
            if (side == active_) {
                update_toolbar();
            }
        });
        connect(side, &ExplorerSide::tab_selection_changed, this,
                [this, side](FileTab* t) { tab_selection_changed(side, t); });
        connect(side, &ExplorerSide::open_requested, this, [this] { open_selection(); });
        connect(side, &ExplorerSide::open_in_other_side_requested, this,
                [this](const fs::path& dir) { open_in_other_side(dir); });
    }
    // focus decides the active side (clicks and Tab move it there)
    connect(qApp, &QApplication::focusChanged, this, [this](QWidget*, QWidget* now) {
        if (ExplorerSide* side = side_of(now); side != nullptr && inside(now, this)) {
            set_active_side(side);
        }
    });
    // commitDataRequest is the session manager's question: the logoff can still be vetoed after it, so it only
    // saves. The operations are stopped when the application really quits.
    connect(qApp, &QGuiApplication::commitDataRequest, this, [this](QSessionManager&) { end_session(); });
    connect(qApp, &QCoreApplication::aboutToQuit, this, [this] {
        // only when nothing asked them to stop yet (the Windows end of the session): after a cancel that an
        // operation ignored there is nothing left to wait for
        if (operations_running() && !stopping_ && !abandoned_) {
            operations_->cancel_all_and_wait(terminate_timeout_);
        }
    });
    update_toolbar();
    // Explorer's Ctrl+Shift+1...8 (works from any focus, text fields too). Shortcuts cover the
    // layouts with symbols on the Shift level (German Shift+2 is a quote); handle_key covers digits on the Shift level.
    for (view::Mode m : view::kAll) {
        auto* a = new QAction(this);
        a->setObjectName(QStringLiteral("view-shortcut-") + QString::fromLatin1(view::info(m).id));
        a->setShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+%1").arg(view::index(m) + 1)));
        a->setShortcutContext(Qt::WindowShortcut);
        connect(a, &QAction::triggered, this, [this, m] {
            if (tab() != nullptr) {
                tab()->set_view_mode(m);
            }
        });
        addAction(a);
    }

    ejector_ = std::make_shared<SystemEjector>();
    services_->on_ejecting_drive = [this](const fs::path& dir) { return on_ejecting_drive(dir); };
    for (ExplorerSide* side : {left_, right_}) {
        connect(&side->tree(), &FolderTree::eject_requested, this,
                [this](const fs::path& root, const std::string& label) { eject(root, label); });
    }
    bookmarks_->add_listener([this] { bookmarks_changed(); });
    bookmarks_changed();
    recent_changed();
    // the desktop's recent files: now and every minute (other programs add to them), and after each open here
    recent_timer_ = new QTimer(this);
    recent_timer_->setInterval(60'000);
    connect(recent_timer_, &QTimer::timeout, this, [this] { load_system_recent(); });
    recent_timer_->start();
    load_system_recent();
    start_volumes(nullptr, platform::volumes::VolumeMonitor::kInterval);

    autosave_ = std::make_unique<Autosave>(s, [this] { collect_session(); }, ticker_);
    autosave_->start();

    QApplication::instance()->installEventFilter(this);
    left_->active_tab()->focus_table();
    if (s.get_bool("window.maximized", false)) {
        setWindowState(windowState() | Qt::WindowMaximized);
    }
}

MainWindow::~MainWindow() {
    QApplication::instance()->removeEventFilter(this);
    autosave_->stop();
    collect_session();
    preview_.reset();  // its job uses the services; a docked pane stays in the splitter until that goes
    for (const QPointer<PropertiesWindow>& p : properties_) {
        delete p.data();  // top-level windows that use the services below
    }
    for (const QPointer<SearchWindow>& w : searches_) {
        delete w.data();
    }
    delete bookmarks_window_.data();
    delete base64_window_.data();
    for (JobHandle& job : eject_jobs_) {
        job.cancel();  // a running eject finishes on its own; its message has no window to go to
    }
    services_->session->save();
    volumes_.reset();
    for (JobHandle& job : target_jobs_) {
        job.cancel();
    }
    // the widgets stop their jobs and watches while the services they use are still there
    delete takeCentralWidget();
    left_ = right_ = active_ = nullptr;
}

// ---- commands ----

void MainWindow::set_show_hidden(bool on) {
    if (on == show_hidden_) {
        return;
    }
    show_hidden_ = on;
    services_->session->put_bool("showHidden", on);
    toolbar_action(QStringLiteral("hidden"))->setChecked(on);
    for (ExplorerSide* side : {left_, right_}) {
        side->update_predicates();  // hidden entries stay in the list: no reload
        side->tree().reload_all();
    }
}

void MainWindow::open_selection() {
    FileTab* t = tab();
    const std::vector<FileEntry> sel = t->selected_entries();
    if (sel.empty()) {
        return;
    }
    if (sel.size() == 1 && sel.front().is_directory()) {
        t->navigate_to(sel.front().path());
        return;
    }
    for (const FileEntry& e : sel) {
        if (!e.is_directory()) {
            const std::string name = e.name();
            // the note goes to the tab the file was opened from, not the one current when the error comes back
            open_file(e.path(), [from = QPointer<FileTab>(t), name](const std::string& message) {
                if (from) {
                    from->set_status_note(qstr("Cannot open " + name + ": " + message));
                }
            });
        }
    }
}

void MainWindow::refresh_active() {
    FileTab* t = tab();
    if (t->current_dir().empty()) {
        return;
    }
    t->refresh();
    active_->tree().refresh_dir(t->current_dir());
}

void MainWindow::edit_address() {
    tab()->edit_address();
}

void MainWindow::focus_filter() {
    tab()->focus_filter();
}

void MainWindow::select_all() {
    tab()->select_all();
}

bool MainWindow::mac_keys() {
    return ui::mac_keys::on();
}

void MainWindow::set_mac_keys_for_tests(std::optional<bool> on) {
    ui::mac_keys::set_for_tests(on);
}

// ---- properties ----

void MainWindow::show_properties(const std::vector<fs::path>& paths, QWidget* owner, std::vector<FileEntry> entries) {
    if (paths.empty()) {
        return;
    }
    auto* w = new PropertiesWindow(*services_, owner != nullptr ? owner : this, paths, std::move(entries));
    properties_.erase(std::remove_if(properties_.begin(), properties_.end(), [](const auto& p) { return !p; }),
                      properties_.end());
    properties_.emplace_back(w);
    w->show();
}

void MainWindow::properties_selection() {
    // nothing selected: the folder itself 
    std::vector<FileEntry> entries = tab()->selected_entries();  // the listed facts: nothing to read here
    std::vector<fs::path> paths;
    for (const FileEntry& e : entries) {
        paths.push_back(e.path());
    }
    if (paths.empty() && !tab()->current_dir().empty()) {
        paths.push_back(tab()->current_dir());  // read by the window's job
    }
    show_properties(paths, nullptr, std::move(entries));
}

std::vector<PropertiesWindow*> MainWindow::properties_windows() const {
    std::vector<PropertiesWindow*> out;
    for (const auto& p : properties_) {
        if (p) {
            out.push_back(p.data());
        }
    }
    return out;
}

// ---- search ----

SearchWindow* MainWindow::search(const fs::path& dir) {
    if (dir.empty()) {
        return nullptr;
    }
    auto* w = new SearchWindow(*this, *services_, *search_history_, dir, show_hidden_);
    searches_.erase(std::remove_if(searches_.begin(), searches_.end(), [](const auto& p) { return !p; }),
                    searches_.end());
    searches_.emplace_back(w);
    w->show();
    w->raise();
    w->activateWindow();
    return w;
}

std::vector<SearchWindow*> MainWindow::searches() const {
    std::vector<SearchWindow*> out;
    for (const auto& w : searches_) {
        if (w) {
            out.push_back(w.data());
        }
    }
    return out;
}

// ---- the second side and tabs ----

void MainWindow::set_dual(bool on) {
    if (on == dual_) {
        return;
    }
    dual_ = on;
    services_->session->put_bool("dual", on);
    if (on) {
        right_->show();
        sides_split_pending_ = true;
        apply_sides_split();
    } else {
        if (!sides_split_pending_) {
            const QList<int> sizes = sides_->sizes();
            if (sizes.size() == 2 && sizes[0] + sizes[1] > 0) {
                services_->session->put_double("split.sides", static_cast<double>(sizes[0]) / (sizes[0] + sizes[1]));
            }
        }
        right_->hide();
        if (active_ == right_) {
            set_active_side(left_);
            left_->active_tab()->focus_table();
        }
    }
    active_->set_active(dual_);
    QAction* a = toolbar_action(QStringLiteral("dual"));
    a->setChecked(dual_);
    for (QPushButton* b : fkeys_) {
        if (b->objectName() == QStringLiteral("fkey-F5") || b->objectName() == QStringLiteral("fkey-F6")) {
            b->setEnabled(dual_);  // copy and move go to the other side
        }
    }
}

void MainWindow::toggle_preview() {
    preview_->set_enabled(!preview_->enabled());
}

void MainWindow::tab_selection_changed(ExplorerSide* side, FileTab* t) {
    if (t != nullptr && side == active_ && t == side->active_tab()) {
        ++recent_preview_;  // a pick in the list wins over a recent file still being read
        preview_->select(t->preview_entry());
    }
}

void MainWindow::preview_recent(ExplorerSide* side, const fs::path& file) {
    const std::uint64_t ticket = ++recent_preview_;
    QPointer<MainWindow> self(this);
    // FileEntry::read stats the file: never on the UI thread
    services_->jobs.io([file](std::stop_token) { return FileEntry::read(file); },
                       [self, side, ticket](FileEntry entry) {
                           if (self && ticket == self->recent_preview_ && side == self->active_) {
                               self->preview_->select(entry);
                           }
                       },
                       [](const std::string&) {});
}

void MainWindow::show_docked_preview(QWidget* pane) {
    if (outer_->indexOf(pane) >= 0) {
        return;
    }
    // add and remove only the pane: re-adding the sides would restyle all of them
    outer_->addWidget(pane);
    outer_->setStretchFactor(0, 1);  // a wider window widens the files, not the preview
    outer_->setStretchFactor(1, 0);
    pane->show();
    preview_split_pending_ = true;
    apply_preview_split();
}

void MainWindow::hide_docked_preview(QWidget* pane) {
    if (outer_->indexOf(pane) < 0) {
        return;
    }
    if (!preview_split_pending_) {
        const QList<int> sizes = outer_->sizes();
        if (sizes.size() == 2 && sizes[0] + sizes[1] > 0) {
            services_->session->put_double("split.preview", static_cast<double>(sizes[0]) / (sizes[0] + sizes[1]));
        }
    }
    pane->hide();  // the preview window takes it back into its own layout (which reparents it)
}

void MainWindow::apply_preview_split() {
    // the saved fraction becomes pixels once the splitter has a width (the first resize of a window)
    const int width = outer_->width();
    if (outer_->count() < 2 || !isVisible() || width <= 1) {
        return;
    }
    const double fraction = std::clamp(services_->session->get_double("split.preview", 0.7), 0.1, 0.9);
    const int first = static_cast<int>(width * fraction);
    outer_->setSizes({first, width - first});
    preview_split_pending_ = false;
}

void MainWindow::showEvent(QShowEvent* event) {
    QMainWindow::showEvent(event);
    if (!shown_once_) {
        shown_once_ = true;
        // once the window is on screen, so the preview can be placed next to it
        if (services_->session->get_bool("preview.enabled", false)) {
            preview_->set_enabled(true);
        }
    }
}

void MainWindow::apply_sides_split() {
    // the saved fraction becomes pixels once the splitter has a width (the first resize of a window)
    const int width = sides_->width();
    if (!dual_ || !isVisible() || width <= 1) {
        return;
    }
    const double fraction = std::clamp(services_->session->get_double("split.sides", 0.5), 0.1, 0.9);
    const int first = static_cast<int>(width * fraction);
    sides_->setSizes({first, width - first});
    sides_split_pending_ = false;
}

void MainWindow::set_active_side(ExplorerSide* side) {
    if (side == active_ || side == nullptr) {
        return;
    }
    active_->set_active(false);
    active_ = side;
    active_->set_active(dual_);
    update_toolbar();
}

void MainWindow::switch_side() {
    if (!dual_) {
        return;
    }
    ExplorerSide* target = active_ == left_ ? right_ : left_;
    set_active_side(target);
    target->active_tab()->focus_table();
}

void MainWindow::cycle_focus(bool back) {
    // the stops in screen order: the tree, the files, and the second side's files when it shows (asked for
    // 2026-12-02). Tab goes forward round them, Shift+Tab back.
    struct Stop {
        ExplorerSide* side;
        bool tree;
    };
    std::vector<Stop> ring;
    if (left_->tree().isVisible()) {
        ring.push_back({left_, true});
    }
    ring.push_back({left_, false});
    if (dual_) {
        ring.push_back({right_, false});
    }
    QWidget* focus = QApplication::focusWidget();
    int at = -1;
    for (std::size_t i = 0; i < ring.size(); ++i) {
        QWidget* w = ring[i].tree ? static_cast<QWidget*>(&ring[i].side->tree())
                                  : static_cast<QWidget*>(ring[i].side->active_tab());
        if (focus != nullptr && w != nullptr && inside(focus, w)) {
            at = static_cast<int>(i);
        }
    }
    if (at < 0) {
        // not on a stop (the second side's tree, clicked into): it sits between the left files and the right files,
        // so forward counts from the left files and back from the right files; elsewhere from the active files
        const int left_files = left_->tree().isVisible() ? 1 : 0;
        const bool right = dual_ && active_ == right_;
        at = right && back ? left_files + 1 : left_files;
    }
    const int n = static_cast<int>(ring.size());
    const Stop next = ring[static_cast<std::size_t>(((at + (back ? -1 : 1)) % n + n) % n)];
    set_active_side(next.side);
    if (next.tree) {
        next.side->tree().setFocus(Qt::TabFocusReason);
    } else {
        next.side->active_tab()->focus_table();
    }
}

void MainWindow::new_tab() {
    const fs::path dir = tab() != nullptr ? tab()->current_dir() : fs::path();
    active_->new_tab(dir.empty() ? os::home() : dir, true);
}

void MainWindow::close_tab() {
    active_->close_active_tab();
}

void MainWindow::open_in_other_side(const fs::path& dir) {
    set_dual(true);
    ExplorerSide* other = active_ == left_ ? right_ : left_;
    FileTab* t = other->active_tab();
    t->navigate_to(dir);
    set_active_side(other);
    t->focus_table();
}

void MainWindow::transfer_to_other(bool move) {
    transfer_to_other(tab()->selected_paths(), move);
}

void MainWindow::transfer_to_other(const std::vector<fs::path>& sources, bool move) {
    if (sources.empty() || !dual_) {
        return;
    }
    const fs::path initial = other_side().active_tab()->current_dir();
    const std::string verb = move ? "Move" : "Copy";
    QDialog* d = dialogs::ask_target(
        this, verb, verb + " " + describe(sources) + " to:", fs_util::to_utf8(initial),
        [this, sources, move, verb](const std::string& text) {
            const fs::path target = fs_util::from_utf8(text);
            // checked in a job: a typed folder may be on a mount that hangs
            std::erase_if(target_jobs_, [](const JobHandle& j) { return j.finished(); });
            target_jobs_.push_back(services_->jobs.io(
                [target](std::stop_token) {
                    std::error_code ec;
                    return fs::is_directory(target, ec);
                },
                [this, sources, move, verb, target](bool is_dir) {
                    if (is_dir) {
                        run_operation(move ? ops::Kind::Move : ops::Kind::Copy, sources, target);
                    } else {
                        dialogs::error(this, verb, "The target folder does not exist:\n" + fs_util::to_utf8(target));
                    }
                },
                [this, verb, target](const std::string&) {
                    dialogs::error(this, verb, "Cannot open the target folder:\n" + fs_util::to_utf8(target));
                }));
        });
    set_dialog_icon(d, operation_icon(move ? ops::Kind::Move : ops::Kind::Copy));
}

QWidget* MainWindow::build_function_bar() {
    auto* bar = new QWidget;
    bar->setObjectName(QStringLiteral("function-bar"));
    auto* row = new QHBoxLayout(bar);
    row->setContentsMargins(6, 3, 6, 3);
    row->setSpacing(4);
    const struct {
        const char* key;
        const char* label;
        std::function<void()> action;
    } keys[] = {
        {"F2", "Rename", [this] { rename_selection(); }},     {"F3", "Preview", [this] { toggle_preview(); }},
        {"F5", "Copy", [this] { transfer_to_other(false); }}, {"F6", "Move", [this] { transfer_to_other(true); }},
        {"F7", "New folder", [this] { new_folder(); }},       {"F8", "Delete", [this] { delete_selection(false); }},
        {"F9", "Dual pane", [this] { toggle_dual(); }},       {"Tab", "Switch side", [this] { switch_side(); }},
    };
    for (const auto& k : keys) {
        auto* b = new QPushButton(QString::fromLatin1(k.key) + QStringLiteral(" ") + QString::fromLatin1(k.label));
        b->setObjectName(QStringLiteral("fkey-") + QString::fromLatin1(k.key));
        b->setFlat(true);
        b->setFocusPolicy(Qt::NoFocus);
        b->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        if (std::string_view(k.key) == "F5" || std::string_view(k.key) == "F6") {
            b->setEnabled(dual_);
        }
        // the button does what its key does; the list keeps (gets back) the focus, also while a dialog opens
        connect(b, &QPushButton::clicked, this, [this, action = k.action] {
            if (FileTab* t = tab()) {
                t->focus_table();
            }
            action();
        });
        row->addWidget(b);
        fkeys_.push_back(b);
    }
    return bar;
}

QPushButton* MainWindow::fkey_button(const QString& key) const {
    for (QPushButton* b : fkeys_) {
        if (b->objectName() == QStringLiteral("fkey-") + key) {
            return b;
        }
    }
    return nullptr;
}

// ---- keys ----

bool MainWindow::eventFilter(QObject* watched, QEvent* event) {
    if (watched == sides_ && event->type() == QEvent::Resize && sides_split_pending_) {
        QTimer::singleShot(0, this, [this] { apply_sides_split(); });  // after the layout settled
    }
    if (watched == outer_ && event->type() == QEvent::Resize && preview_split_pending_) {
        QTimer::singleShot(0, this, [this] { apply_preview_split(); });
    }
    if (event->type() == QEvent::MouseButtonPress) {
        // a press anywhere in a side makes it the active one (focus follows for lists and the tree)
        auto* w = qobject_cast<QWidget*>(watched);
        if (ExplorerSide* side = side_of(w); side != nullptr && inside(w, this)) {
            set_active_side(side);
        }
        return false;
    }
    if (event->type() != QEvent::KeyPress) {
        return QMainWindow::eventFilter(watched, event);
    }
    QWidget* focus = QApplication::focusWidget();
    if (focus == nullptr || watched != focus || !inside(focus, this)) {
        return false;
    }
    return handle_key(static_cast<QKeyEvent*>(event), focus);
}

namespace {

}  // namespace

bool MainWindow::handle_key(QKeyEvent* e, QWidget* focus) {
    const bool typing = is_text_input(focus);
    const bool in_list = !typing && tab()->is_list_widget(focus);
    const bool in_tree = !typing && inside(focus, &active_->tree());
    const int key = e->key();
    const auto mods = e->modifiers();
    const bool shortcut = mods & Qt::ControlModifier;
    const bool alt = mods & Qt::AltModifier;
    const bool shift = mods & Qt::ShiftModifier;
    const bool mac = mac_keys();  // Finder's keys too

    std::function<void()> action;
    if (key == Qt::Key_F3 && !shortcut && !alt) {
        action = [this] { toggle_preview(); };  // also from a text field
    } else if (shortcut && !alt && key == Qt::Key_T) {
        action = [this] { new_tab(); };
    } else if (shortcut && !alt && key == Qt::Key_W) {
        action = [this] { close_tab(); };
    } else if (key == Qt::Key_F9 && !shortcut && !alt) {
        action = [this] { toggle_dual(); };
    } else if (shortcut && shift && !alt && key >= Qt::Key_1 && key <= Qt::Key_8) {
        // layouts with the digits on the Shift level (AZERTY, Czech) deliver Key_1..8 with no shortcut match: Qt treats
        // Shift as consumed by the digit. When the QActions above match, the key never gets here.
        const view::Mode mode = view::kAll[static_cast<std::size_t>(key - Qt::Key_1)];
        action = [this, mode] { tab()->set_view_mode(mode); };
    } else if (shortcut && !alt && key == Qt::Key_L) {
        action = [this] { edit_address(); };
    } else if (shortcut && shift && !alt && key == Qt::Key_F) {
        action = [this] { search(tab()->current_dir()); };
    } else if (shortcut && shift && !alt && key == Qt::Key_B) {
        action = [this] { manage_bookmarks(); };
    } else if (shortcut && !alt && !shift && key == Qt::Key_F) {
        action = [this] { focus_filter(); };
    } else if ((shortcut && !alt && key == Qt::Key_H) || (shortcut && shift && key == Qt::Key_Period)) {
        action = [this] { toggle_hidden(); };
    } else if (shortcut && !alt && key == Qt::Key_R) {
        action = [this] { refresh_active(); };
    } else if (shortcut && !alt && !shift && key == Qt::Key_D) {
        action = [this] { toggle_bookmark(tab()->current_dir()); };  // from the tree or the address bar too
    } else if ((key == Qt::Key_Tab || key == Qt::Key_Backtab) && !shortcut && !alt && !editable_text(focus)) {
        // tree, files, the other side's files; from anywhere in the window (the docked preview's text, the
        // tab bar, a tool box) but a field being typed into, which keeps Tab (asked for 2026-12-08)
        const bool back = key == Qt::Key_Backtab || shift;
        action = [this, back] { cycle_focus(back); };
    } else if (!typing) {
        if (in_list && key == Qt::Key_Space && !shortcut && !alt && !shift && !(mac && (mods & Qt::MetaModifier)) &&
                   !tab()->table()->typing_ahead()) {  // the Mac's Ctrl+Space is the list's own (mac_keys)
            action = [this] { tab()->toggle_focused(); };  // a space within a typed name goes to type-ahead
        } else if (shortcut && !alt && (key == Qt::Key_Equal || key == Qt::Key_Plus)) {
            action = [this] { tab()->resize_items(+1); };  // icon views and Tiles only; a no-op elsewhere
        } else if (shortcut && !alt && key == Qt::Key_Minus) {
            action = [this] { tab()->resize_items(-1); };
        } else if (in_list && (((key == Qt::Key_Return || key == Qt::Key_Enter) && !alt) ||
                               (mac && shortcut && !alt && key == Qt::Key_Down))) {
            action = [this] { open_selection(); };
        } else if ((key == Qt::Key_Return || key == Qt::Key_Enter) && alt && !shortcut) {
            action = [this] { properties_selection(); };
        } else if ((alt && key == Qt::Key_Left) || (shortcut && key == Qt::Key_BracketLeft)) {
            action = [this] { tab()->back(); };
        } else if ((alt && key == Qt::Key_Right) || (shortcut && key == Qt::Key_BracketRight)) {
            action = [this] { tab()->forward(); };
        } else if ((alt && key == Qt::Key_Up) || (mac && shortcut && !alt && key == Qt::Key_Up) ||
                   (in_list && key == Qt::Key_Backspace && !shortcut)) {
            action = [this] { tab()->up(); };
        } else if (in_list && shortcut && !alt && key == Qt::Key_A) {
            action = [this] { select_all(); };
        } else if (in_list && !alt &&
                   ((!shortcut && (key == Qt::Key_Delete || key == Qt::Key_F8)) ||
                    (mac && shortcut && key == Qt::Key_Backspace))) {
            action = [this, shift] { delete_selection(shift); };
        } else if (in_list && key == Qt::Key_F2 && !shortcut && !alt) {
            action = [this] { rename_selection(); };
        } else if (key == Qt::Key_F5 && !shortcut && !alt) {
            action = [this] { transfer_to_other(false); };
        } else if (key == Qt::Key_F6 && !shortcut && !alt) {
            action = [this] { transfer_to_other(true); };
        } else if ((key == Qt::Key_F7 && !shortcut && !alt) || (shortcut && shift && !alt && key == Qt::Key_N)) {
            action = [this] { new_folder(); };
        } else if (in_list && shortcut && !alt && key == Qt::Key_C) {
            action = [this] { clipboard_put(false); };
        } else if (in_list && shortcut && !alt && key == Qt::Key_X) {
            action = [this] { clipboard_put(true); };
        } else if ((in_list || in_tree) && shortcut && !alt && key == Qt::Key_V) {
            action = [this] { paste(); };
        }
    }
    if (!action) {
        return false;
    }
    e->accept();
    action();
    return true;
}

}  // namespace fileem::ui
