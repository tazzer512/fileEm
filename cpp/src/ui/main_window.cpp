#include "ui/main_window.h"

#include <QAbstractSpinBox>
#include <QApplication>
#include <QCloseEvent>
#include <QComboBox>
#include <QKeyEvent>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QScreen>
#include <QStyle>
#include <QTextEdit>
#include <algorithm>
#include <chrono>
#include <fstream>
#include <system_error>

#include "core/fs_util.h"
#include "core/os.h"
#include "ui/dialogs.h"
#include "ui/properties_window.h"
#include "ui/qt_text.h"

namespace fileem::ui {

namespace {

bool is_text_input(const QWidget* w) {
    if (qobject_cast<const QLineEdit*>(w) || qobject_cast<const QTextEdit*>(w) ||
        qobject_cast<const QPlainTextEdit*>(w) || qobject_cast<const QAbstractSpinBox*>(w)) {
        return true;
    }
    const auto* combo = qobject_cast<const QComboBox*>(w);
    return combo != nullptr && combo->isEditable();
}

bool inside(const QWidget* w, const QWidget* container) {
    return w != nullptr && container != nullptr && (w == container || container->isAncestorOf(w));
}

}  // namespace

MainWindow::MainWindow(std::unique_ptr<Session> session, QWidget* parent) : QMainWindow(parent), ticker_(this) {
    setObjectName(QStringLiteral("main-window"));
    setWindowTitle(QStringLiteral("fileEm"));
    if (!session) {
        session = Session::load();
    }
    services_ = std::make_unique<Services>(std::move(session));
    Session& s = *services_->session;

    show_hidden_ = s.get_bool("showHidden", false);
    resize(std::max(400, s.get_int("window.w", 1100)), std::max(300, s.get_int("window.h", 700)));
    if (s.get("window.x") && s.get("window.y")) {
        move(static_cast<int>(s.get_double("window.x", 0)), static_cast<int>(s.get_double("window.y", 0)));
    }

    operations_ = new OperationUi(*services_, this);
    left_ = new ExplorerSide(*services_, [this] { return show_hidden_; }, "left");
    setCentralWidget(left_);
    build_toolbar();

    connect(left_, &ExplorerSide::tab_navigated, this, [this](FileTab*) { update_toolbar(); });
    connect(left_->active_tab(), &FileTab::history_changed, this, [this] { update_toolbar(); });
    connect(left_->active_tab(), &FileTab::open_requested, this, [this] { open_selection(); });
    update_toolbar();

    volumes_ = std::make_unique<platform::volumes::VolumeMonitor>(services_->jobs, services_->dispatcher);
    volumes_->start([this](const std::vector<platform::Volume>& vols) { left_->tree().sync_volumes(vols); });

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
    for (const QPointer<PropertiesWindow>& p : properties_) {
        delete p.data();  // top-level windows that use the services below
    }
    autosave_->stop();
    collect_session();
    services_->session->save();
    volumes_.reset();
    // the widgets stop their jobs and watches while the services they use are still there
    delete takeCentralWidget();
    left_ = nullptr;
}

// ---- toolbar ----

QAction* MainWindow::add_action(const QString& name, const QString& text, const QIcon& icon, const QString& tip) {
    QAction* a = toolbar_->addAction(icon, text);
    a->setObjectName(name);
    a->setToolTip(tip);
    return a;
}

void MainWindow::build_toolbar() {
    toolbar_ = addToolBar(QStringLiteral("Navigation"));
    toolbar_->setObjectName(QStringLiteral("toolbar"));
    toolbar_->setMovable(false);
    toolbar_->setFloatable(false);
    toolbar_->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    QStyle* st = style();
    connect(add_action(QStringLiteral("back"), QStringLiteral("Back"), st->standardIcon(QStyle::SP_ArrowBack),
                       QStringLiteral("Back (Alt+Left)")),
            &QAction::triggered, this, [this] { tab()->back(); });
    connect(add_action(QStringLiteral("forward"), QStringLiteral("Forward"), st->standardIcon(QStyle::SP_ArrowForward),
                       QStringLiteral("Forward (Alt+Right)")),
            &QAction::triggered, this, [this] { tab()->forward(); });
    connect(add_action(QStringLiteral("up"), QStringLiteral("Up"), st->standardIcon(QStyle::SP_ArrowUp),
                       QStringLiteral("Up (Alt+Up, Backspace)")),
            &QAction::triggered, this, [this] { tab()->up(); });
    connect(add_action(QStringLiteral("refresh"), QStringLiteral("Refresh"), st->standardIcon(QStyle::SP_BrowserReload),
                       QStringLiteral("Refresh (Ctrl+R)")),
            &QAction::triggered, this, [this] { refresh_active(); });
    toolbar_->addSeparator();
    QAction* hidden = add_action(QStringLiteral("hidden"), QStringLiteral("Hidden files"), QIcon(),
                                 QStringLiteral("Show hidden files (Ctrl+H)"));
    hidden->setCheckable(true);
    hidden->setChecked(show_hidden_);
    connect(hidden, &QAction::triggered, this, [this](bool on) { set_show_hidden(on); });

    auto* spacer = new QWidget;
    spacer->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    toolbar_->addWidget(spacer);
    // Placeholders: they come with later milestones (M8 second side, M12 preview, M15 theme and About).
    const struct {
        const char* name;
        const char* text;
        const char* tip;
    } later[] = {
        {"dual", "Two sides", "Two sides (F9): not in the C++ app yet"},
        {"preview", "Preview", "Preview (F3): not in the C++ app yet"},
        {"theme", "Theme", "Theme: not in the C++ app yet"},
        {"about", "About", "About fileEm: not in the C++ app yet"},
    };
    for (const auto& p : later) {
        QAction* a =
            add_action(QString::fromLatin1(p.name), QString::fromLatin1(p.text), QIcon(), QString::fromLatin1(p.tip));
        a->setEnabled(false);
    }
}

QAction* MainWindow::toolbar_action(const QString& name) const {
    for (QAction* a : toolbar_->actions()) {
        if (a->objectName() == name) {
            return a;
        }
    }
    return nullptr;
}

void MainWindow::update_toolbar() {
    FileTab* t = tab();
    toolbar_action(QStringLiteral("back"))->setEnabled(t != nullptr && t->can_go_back());
    toolbar_action(QStringLiteral("forward"))->setEnabled(t != nullptr && t->can_go_forward());
    toolbar_action(QStringLiteral("up"))->setEnabled(t != nullptr && t->can_go_up());
}

// ---- commands ----

void MainWindow::set_show_hidden(bool on) {
    if (on == show_hidden_) {
        return;
    }
    show_hidden_ = on;
    services_->session->put_bool("showHidden", on);
    toolbar_action(QStringLiteral("hidden"))->setChecked(on);
    left_->active_tab()->update_predicate();  // hidden entries stay in the list: no reload
    left_->tree().reload_all();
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
            services_->shell.open(e.path(), [this, name](const std::string& message) {
                tab()->set_status_note(qstr("Cannot open " + name + ": " + message));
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
    left_->tree().refresh_dir(t->current_dir());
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

// ---- file commands ----

namespace {

namespace fs = std::filesystem;

std::string describe(const std::vector<fs::path>& paths) {
    return paths.size() == 1 ? "\"" + fs_util::display_name(paths[0]) + "\"" : std::to_string(paths.size()) + " items";
}

bool exists_nofollow(const fs::path& p) {
    std::error_code ec;
    return fs::symlink_status(p, ec).type() != fs::file_type::not_found && !ec;
}

}  // namespace

ops::Handle MainWindow::run_operation(ops::Kind kind, const std::vector<fs::path>& sources, const fs::path& target) {
    if (sources.empty()) {
        return {};
    }
    return operations_->run(kind, sources, target, [this](const std::set<fs::path>& dirs) { refresh_dirs(dirs); });
}

void MainWindow::refresh_dirs(const std::set<fs::path>& dirs) {
    FileTab* t = tab();
    if (t != nullptr && !t->current_dir().empty() && dirs.count(t->current_dir()) > 0) {
        t->refresh();
    }
    for (const fs::path& d : dirs) {
        left_->tree().refresh_dir(d);
    }
}

void MainWindow::show_created(const fs::path& dir, const fs::path& item) {
    FileTab* t = tab();
    if (t != nullptr && t->current_dir() == dir) {
        t->refresh(item);
    }
    left_->tree().refresh_dir(dir);
}

void MainWindow::new_folder() {
    new_folder_in(tab()->current_dir());
}

void MainWindow::new_folder_in(const fs::path& dir) {
    create_in(dir, true);
}

void MainWindow::new_file_in(const fs::path& dir) {
    create_in(dir, false);
}

void MainWindow::create_in(const fs::path& dir, bool folder) {
    if (dir.empty()) {
        return;
    }
    const std::string title = folder ? "New folder" : "New text file";
    const std::string initial = fs_util::display_name(
        fs_util::unique_name(dir / fs_util::from_utf8(folder ? "New folder" : "New text file.txt"), false));
    dialogs::ask_name(
        this, title, folder ? "Folder name:" : "File name:", initial,
        [dir](const std::string& name) -> std::optional<std::string> {
            if (exists_nofollow(dir / fs_util::from_utf8(name))) {
                return "An item named \"" + name + "\" already exists.";
            }
            return std::nullopt;
        },
        [this, dir, folder, title](const std::string& name) {
            const fs::path created = dir / fs_util::from_utf8(name);
            std::error_code ec;
            bool ok = false;
            if (folder) {
                ok = fs::create_directory(created, ec);
            } else {
                std::ofstream out(created, std::ios::binary | std::ios::app);
                ok = static_cast<bool>(out);
                if (!ok) {
                    ec = std::make_error_code(std::errc::permission_denied);
                }
            }
            if (ok) {
                show_created(dir, created);
            } else {
                dialogs::error(this, title, "Cannot create \"" + name + "\":\n" + (ec ? ec.message() : "it exists"));
            }
        });
}

void MainWindow::rename_selection() {
    const std::vector<fs::path> sel = tab()->selected_paths();
    if (sel.size() == 1) {
        rename(sel[0]);
    }
}

void MainWindow::rename(const fs::path& src, std::function<void(const fs::path&, const fs::path&)> on_renamed) {
    const std::string old_name = fs_util::display_name(src);
    dialogs::ask_name(
        this, "Rename", "New name:", old_name,
        [src, old_name](const std::string& name) -> std::optional<std::string> {
            const fs::path target = src.parent_path() / fs_util::from_utf8(name);
            std::error_code ec;
            if (name != old_name && exists_nofollow(target) && !fs::equivalent(src, target, ec)) {
                return "An item named \"" + name + "\" already exists.";
            }
            return std::nullopt;
        },
        [this, src, old_name, on_renamed = std::move(on_renamed)](const std::string& name) {
            if (name == old_name) {
                return;
            }
            const fs::path target = src.parent_path() / fs_util::from_utf8(name);
            std::error_code ec;
            if (exists_nofollow(target) && fs::equivalent(src, target, ec)) {
                // a case-only rename on a case-insensitive file system: through a free name
                const fs::path tmp =
                    fs_util::unique_name(src.parent_path() / fs_util::from_utf8(name + ".renaming"), false);
                fs::rename(src, tmp, ec);
                if (!ec) {
                    fs::rename(tmp, target, ec);
                }
            } else if (exists_nofollow(target)) {
                dialogs::error(this, "Rename", "An item named \"" + name + "\" already exists.");
                return;
            } else {
                fs::rename(src, target, ec);
            }
            if (ec) {
                dialogs::error(this, "Rename", "Cannot rename \"" + old_name + "\":\n" + ec.message());
                return;
            }
            // tabs inside a renamed folder follow it
            FileTab* t = tab();
            const fs::path cur = t->current_dir();
            if (!cur.empty() && fs_util::is_same_or_inside(cur, src)) {
                t->navigate_to(target / cur.lexically_relative(src));
            }
            show_created(src.parent_path(), target);
            if (on_renamed) {
                on_renamed(src, target);
            }
        });
}

void MainWindow::delete_selection(bool permanent) {
    delete_paths(tab()->selected_paths(), permanent);
}

void MainWindow::delete_paths(const std::vector<fs::path>& paths, bool permanent) {
    if (paths.empty()) {
        return;
    }
    const bool trash = !permanent && services_->trash && services_->trash->supported();
    const std::string what = describe(paths);
    const std::string question =
        trash ? "Move " + what + " to the Trash?" : "Permanently delete " + what + "?\n\nThis cannot be undone.";
    dialogs::confirm(this, trash ? "Move to Trash" : "Delete permanently", question, trash ? "Move to Trash" : "Delete",
                     [this, paths, trash] { run_operation(trash ? ops::Kind::Trash : ops::Kind::Delete, paths, {}); });
}

void MainWindow::clipboard_put(bool cut) {
    clipboard_put(tab()->selected_paths(), cut);
}

void MainWindow::clipboard_put(const std::vector<fs::path>& paths, bool cut) {
    if (!paths.empty()) {
        services_->clipboard.put(paths, cut);
    }
}

void MainWindow::paste() {
    paste_into(tab()->current_dir());
}

void MainWindow::paste_into(const fs::path& target) {
    const std::vector<fs::path> files = services_->clipboard.files();
    if (files.empty() || target.empty()) {
        return;
    }
    const bool move = services_->clipboard.is_cut();
    run_operation(move ? ops::Kind::Move : ops::Kind::Copy, files, target);
    if (move) {
        services_->clipboard.clear_after_move();
    }
}

void MainWindow::duplicate(const std::vector<fs::path>& paths) {
    if (!paths.empty() && paths[0].has_parent_path()) {
        run_operation(ops::Kind::Copy, paths, paths[0].parent_path());
    }
}

bool MainWindow::busy() const {
    return left_->active_tab()->busy() || left_->tree().busy() || operations_running();
}

// ---- session ----

void MainWindow::collect_session() {
    Session& s = *services_->session;
    s.put_bool("window.maximized", isMaximized());
    if (!isMaximized() && !isMinimized()) {
        s.put_double("window.x", x());
        s.put_double("window.y", y());
        s.put_double("window.w", width());
        s.put_double("window.h", height());
    }
    s.put_bool("showHidden", show_hidden_);
    left_->save(s);
}

void MainWindow::save_session() {
    collect_session();
    services_->session->save();
}

void MainWindow::closeEvent(QCloseEvent* event) {
    if (!quit_confirmed_ && operations_running()) {
        event->ignore();
        if (!stopping_) {
            ask_quit_with_operations();
        }
        return;
    }
    save_session();
    close_satellite_windows();
    QMainWindow::closeEvent(event);
}

void MainWindow::close_satellite_windows() {
    // top-level windows of their own (so dialogs on this window never block them): they go with it
    for (const QPointer<PropertiesWindow>& p : properties_) {
        if (p) {
            p->close();
        }
    }
    operations_->hide_progress();
}

void MainWindow::prepare_abandon() {
    autosave_->stop();
    autosave_->wait_for_tick_write();
}

void MainWindow::ask_quit_with_operations() {
    const std::size_t n = operations_->running_count();
    const std::string what = n == 1 ? "An operation is" : std::to_string(n) + " operations are";
    dialogs::confirm(this, "Operations running",
                     what + " still running.\n\nStop " + (n == 1 ? "it" : "them") +
                         " and quit? Files already copied or moved stay where they are; nothing is left half-written.",
                     "Stop and quit", [this] {
                         stopping_ = true;
                         centralWidget()->setEnabled(false);
                         setWindowTitle(QStringLiteral("Stopping operations\u2026 \u2014 fileEm"));
                         operations_->cancel_all(quit_timeout_, [this](bool all_stopped) {
                             // an operation that ignored the cancel is left behind (see operations_abandoned)
                             abandoned_ = !all_stopped;
                             quit_confirmed_ = true;
                             close();
                         });
                     });
}

// ---- properties ----

void MainWindow::show_properties(const std::vector<fs::path>& paths) {
    if (paths.empty()) {
        return;
    }
    auto* w = new PropertiesWindow(*services_, this, paths);
    properties_.erase(std::remove_if(properties_.begin(), properties_.end(), [](const auto& p) { return !p; }),
                      properties_.end());
    properties_.emplace_back(w);
    w->show();
}

void MainWindow::properties_selection() {
    // nothing selected: the folder itself (Java's properties())
    std::vector<fs::path> paths = tab()->selected_paths();
    if (paths.empty() && !tab()->current_dir().empty()) {
        paths.push_back(tab()->current_dir());
    }
    show_properties(paths);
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

// ---- keys ----

bool MainWindow::eventFilter(QObject* watched, QEvent* event) {
    if (event->type() != QEvent::KeyPress) {
        return QMainWindow::eventFilter(watched, event);
    }
    QWidget* focus = QApplication::focusWidget();
    if (focus == nullptr || watched != focus || !inside(focus, this)) {
        return false;
    }
    return handle_key(static_cast<QKeyEvent*>(event), focus);
}

bool MainWindow::handle_key(QKeyEvent* e, QWidget* focus) {
    const bool typing = is_text_input(focus);
    const bool in_list = !typing && inside(focus, tab()->table());
    const bool in_tree = !typing && inside(focus, &left_->tree());
    const int key = e->key();
    const auto mods = e->modifiers();
    const bool shortcut = mods & Qt::ControlModifier;
    const bool alt = mods & Qt::AltModifier;
    const bool shift = mods & Qt::ShiftModifier;

    std::function<void()> action;
    if (shortcut && !alt && key == Qt::Key_L) {
        action = [this] { edit_address(); };
    } else if (shortcut && !alt && !shift && key == Qt::Key_F) {
        action = [this] { focus_filter(); };
    } else if ((shortcut && !alt && key == Qt::Key_H) || (shortcut && shift && key == Qt::Key_Period)) {
        action = [this] { toggle_hidden(); };
    } else if (shortcut && !alt && key == Qt::Key_R) {
        action = [this] { refresh_active(); };
    } else if (!typing) {
        if (in_list && key == Qt::Key_Space && !shortcut && !alt && !shift && !tab()->table()->typing_ahead()) {
            action = [this] { tab()->table()->toggle_focused(); };  // a space within a typed name goes to type-ahead
        } else if (in_list && (key == Qt::Key_Return || key == Qt::Key_Enter) && !alt) {
            action = [this] { open_selection(); };
        } else if ((key == Qt::Key_Return || key == Qt::Key_Enter) && alt && !shortcut) {
            action = [this] { properties_selection(); };
        } else if ((alt && key == Qt::Key_Left) || (shortcut && key == Qt::Key_BracketLeft)) {
            action = [this] { tab()->back(); };
        } else if ((alt && key == Qt::Key_Right) || (shortcut && key == Qt::Key_BracketRight)) {
            action = [this] { tab()->forward(); };
        } else if ((alt && key == Qt::Key_Up) || (in_list && key == Qt::Key_Backspace && !shortcut)) {
            action = [this] { tab()->up(); };
        } else if (in_list && shortcut && !alt && key == Qt::Key_A) {
            action = [this] { select_all(); };
        } else if (in_list && !shortcut && !alt && (key == Qt::Key_Delete || key == Qt::Key_F8)) {
            action = [this, shift] { delete_selection(shift); };
        } else if (in_list && key == Qt::Key_F2 && !shortcut && !alt) {
            action = [this] { rename_selection(); };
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
