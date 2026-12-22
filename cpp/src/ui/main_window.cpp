#include "ui/main_window.h"

#include "ui/icon_label.h"

#include "platform/recent_system.h"


#include <QAbstractSpinBox>
#include <QActionGroup>
#include <QDialog>
#include <QSysInfo>
#include <QApplication>
#include <QCloseEvent>
#include <QComboBox>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QScreen>
#include <QShowEvent>
#include <QSessionManager>
#include <QStyle>
#include <QTextEdit>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <algorithm>
#include <chrono>
#include <fstream>
#include <mutex>
#include <system_error>

#include "core/app_info.h"
#include "core/fs_util.h"
#include "core/theme.h"
#include "core/os.h"
#include "platform/clipboard.h"
#include "platform/shell.h"
#include "ui/base64_window.h"
#include "ui/bookmarks_window.h"
#include "ui/context_menu.h"
#include "ui/dialogs.h"
#include "ui/dnd.h"
#include "ui/preview_window.h"
#include "ui/properties_window.h"
#include "ui/search_window.h"
#include "ui/qt_text.h"
#include "ui/themes.h"
#include "ui/mdi.h"
#include "ui/mac_keys.h"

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

/// The side a widget belongs to, or null.
ExplorerSide* side_of(QWidget* w) {
    for (; w != nullptr; w = w->parentWidget()) {
        if (auto* s = qobject_cast<ExplorerSide*>(w)) {
            return s;
        }
    }
    return nullptr;
}

bool on_any(const fs::path& dir, const std::vector<fs::path>& roots) {
    return !dir.empty() && std::any_of(roots.begin(), roots.end(),
                                       [&](const fs::path& r) { return fs_util::is_same_or_inside(dir, r); });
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

std::string describe(const std::vector<std::filesystem::path>& paths) {
    return paths.size() == 1 ? "\"" + fs_util::display_name(paths[0]) + "\"" : std::to_string(paths.size()) + " items";
}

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

// ---- toolbar ----

QAction* MainWindow::add_action(const QString& name, const QString& text, const QIcon& icon, const QString& tip) {
    // icon-only; the text stays the action's (its accessible name, and tests find it by it)
    QAction* a = toolbar_->addAction(icon, text);
    a->setObjectName(name);
    a->setToolTip(tip);
    return a;
}

namespace {

/// A toolbar icon (18 px on a flat button), in the toolbar's icon colour (the macOS theme's from the system's icons).
QIcon tool_icon(mdi::Name name) {
    return mdi::toolbar_icon(name);
}

/// Marks a toolbar button with the icon name it shows (tests tell the icons apart by it).
void mark_icon(QToolBar* bar, QAction* a, mdi::Name name) {
    a->setProperty("icon-id", mdi::id(name));
    if (QWidget* w = bar->widgetForAction(a)) {
        w->setProperty("icon-id", mdi::id(name));
    }
}

}  // namespace

void MainWindow::build_toolbar() {
    toolbar_ = addToolBar(QStringLiteral("Navigation"));
    toolbar_->setObjectName(QStringLiteral("toolbar"));
    toolbar_->setMovable(false);
    toolbar_->setFloatable(false);
    toolbar_->setToolButtonStyle(Qt::ToolButtonIconOnly);
    toolbar_->setIconSize(QSize(mdi::kToolbarSize, mdi::kToolbarSize));
    // back, forward, up, refresh | new folder, cut, copy, paste, rename, delete, properties |
    // new tab, bookmark, then on the right view, preview, hidden, dual, palette, light/dark, about
    const auto button = [this](const QString& name, const QString& text, mdi::Name icon, const QString& tip) {
        QAction* a = add_action(name, text, tool_icon(icon), tip);
        mark_icon(toolbar_, a, icon);
        return a;
    };
    connect(button(QStringLiteral("back"), QStringLiteral("Back"), "mdi2a-arrow-left", QStringLiteral("Back (Alt+Left)")),
            &QAction::triggered, this, [this] { tab()->back(); });
    connect(button(QStringLiteral("forward"), QStringLiteral("Forward"), "mdi2a-arrow-right",
                   QStringLiteral("Forward (Alt+Right)")),
            &QAction::triggered, this, [this] { tab()->forward(); });
    connect(button(QStringLiteral("up"), QStringLiteral("Up"), "mdi2a-arrow-up", QStringLiteral("Up (Alt+Up, Backspace)")),
            &QAction::triggered, this, [this] { tab()->up(); });
    connect(button(QStringLiteral("refresh"), QStringLiteral("Refresh"), "mdi2r-refresh",
                   QStringLiteral("Refresh (Ctrl+R)")),
            &QAction::triggered, this, [this] { refresh_active(); });
    toolbar_->addSeparator();
    connect(button(QStringLiteral("newfolder"), QStringLiteral("New folder"), "mdi2f-folder-plus",
                   QStringLiteral("New folder (F7)")),
            &QAction::triggered, this, [this] { new_folder(); });
    connect(button(QStringLiteral("cut"), QStringLiteral("Cut"), "mdi2c-content-cut", QStringLiteral("Cut (Ctrl+X)")),
            &QAction::triggered, this, [this] { clipboard_put(true); });
    connect(button(QStringLiteral("copy"), QStringLiteral("Copy"), "mdi2c-content-copy", QStringLiteral("Copy (Ctrl+C)")),
            &QAction::triggered, this, [this] { clipboard_put(false); });
    connect(button(QStringLiteral("paste"), QStringLiteral("Paste"), "mdi2c-content-paste",
                   QStringLiteral("Paste (Ctrl+V)")),
            &QAction::triggered, this, [this] { paste(); });
    connect(button(QStringLiteral("rename"), QStringLiteral("Rename"), "mdi2r-rename-box", QStringLiteral("Rename (F2)")),
            &QAction::triggered, this, [this] { rename_selection(); });
    connect(button(QStringLiteral("delete"), QStringLiteral("Delete"), "mdi2d-delete", QStringLiteral("Delete (Del)")),
            &QAction::triggered, this, [this] { delete_selection(false); });
    connect(button(QStringLiteral("properties"), QStringLiteral("Properties"), "mdi2i-information-outline",
                   QStringLiteral("Properties (Alt+Enter)")),
            &QAction::triggered, this, [this] { properties_selection(); });
    toolbar_->addSeparator();
    connect(button(QStringLiteral("newtab"), QStringLiteral("New tab"), "mdi2t-tab-plus", QStringLiteral("New tab (Ctrl+T)")),
            &QAction::triggered, this, [this] { new_tab(); });
    connect(button(QStringLiteral("bookmark"), QStringLiteral("Bookmark"), "mdi2b-bookmark-outline",
                   QStringLiteral("Bookmark this folder (Ctrl+D)")),
            &QAction::triggered, this, [this] {
                if (FileTab* t = tab(); t != nullptr && !t->current_dir().empty()) {
                    toggle_bookmark(t->current_dir());
                }
            });

    auto* spacer = new QWidget;
    spacer->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    toolbar_->addWidget(spacer);
    QAction* view_action = button(QStringLiteral("view"), QStringLiteral("View"), "mdi2v-view-grid-outline",
                                  QStringLiteral("View (Ctrl+Shift+1\u20268, Ctrl+wheel)"));
    view_menu_ = new QMenu(this);
    view_action->setMenu(view_menu_);
    if (auto* b = qobject_cast<QToolButton*>(toolbar_->widgetForAction(view_action))) {
        b->setPopupMode(QToolButton::InstantPopup);
    }
    connect(view_menu_, &QMenu::aboutToShow, this, [this] { view_menu(); });
    connect(view_menu_, &QMenu::aboutToHide, this, [this] {
        QTimer::singleShot(0, this, [this] {
            if (FileTab* t = tab()) {
                t->focus_table();
            }
        });
    });
    QAction* preview =
        button(QStringLiteral("preview"), QStringLiteral("Preview"), "mdi2f-file-eye-outline", QStringLiteral("Preview (F3)"));
    preview->setCheckable(true);
    preview->setChecked(false);  // on once the window is shown (the session says)
    connect(preview, &QAction::triggered, this, [this](bool on) { preview_->set_enabled(on); });
    QAction* hidden = button(QStringLiteral("hidden"), QStringLiteral("Hidden files"), "mdi2e-eye",
                             QStringLiteral("Show hidden files (Ctrl+H)"));
    hidden->setCheckable(true);
    hidden->setChecked(show_hidden_);
    connect(hidden, &QAction::triggered, this, [this](bool on) { set_show_hidden(on); });
    QAction* dual = button(QStringLiteral("dual"), QStringLiteral("Two sides"), "mdi2v-view-split-vertical",
                           QStringLiteral("Two sides, Commander style (F9)"));
    dual->setCheckable(true);
    dual->setChecked(dual_);
    connect(dual, &QAction::triggered, this, [this](bool on) { set_dual(on); });
    // Tools (asked for 2026-12-08): small helpers in windows of their own
    QAction* tools_action = button(QStringLiteral("tools"), QStringLiteral("Tools"), "mdi2t-tools", QStringLiteral("Tools"));
    tools_menu_ = new QMenu(this);
    tools_menu_->setObjectName(QStringLiteral("tools-menu"));
    tools_action->setMenu(tools_menu_);
    if (auto* b = qobject_cast<QToolButton*>(toolbar_->widgetForAction(tools_action))) {
        b->setPopupMode(QToolButton::InstantPopup);
    }
    QAction* base64 = tools_menu_->addAction(QStringLiteral("Base64 encode / decode\u2026"));
    base64->setObjectName(QStringLiteral("tools-base64"));
    connect(base64, &QAction::triggered, this, [this] { open_base64(); });
    QAction* palette_action =
        button(QStringLiteral("theme"), QStringLiteral("Theme"), "mdi2p-palette-outline", QStringLiteral("Theme"));
    theme_menu_ = new QMenu(this);
    theme_menu_->setObjectName(QStringLiteral("theme-menu"));
    palette_action->setMenu(theme_menu_);
    if (auto* b = qobject_cast<QToolButton*>(toolbar_->widgetForAction(palette_action))) {
        b->setPopupMode(QToolButton::InstantPopup);
    }
    auto* families = new QActionGroup(theme_menu_);
    for (theme::Family f : theme::kFamilies) {
        QAction* a = theme_menu_->addAction(qstr(std::string(theme::label(f))));
        a->setObjectName(QStringLiteral("theme-") + qstr(std::string(theme::id(f))));
        a->setCheckable(true);
        a->setActionGroup(families);
        connect(a, &QAction::triggered, this, [this, f] {
            themes::apply(f);
            remember_theme();
        });
    }
    theme_menu_->addSeparator();
    auto* modes = new QActionGroup(theme_menu_);
    for (const bool mode_dark : {false, true}) {
        QAction* a = theme_menu_->addAction(mode_dark ? QStringLiteral("Dark") : QStringLiteral("Light"));
        a->setObjectName(mode_dark ? QStringLiteral("theme-dark") : QStringLiteral("theme-light"));
        a->setCheckable(true);
        a->setActionGroup(modes);
        connect(a, &QAction::triggered, this, [this, mode_dark] {
            themes::apply(mode_dark);
            remember_theme();
        });
    }
    // the light/dark button changes the theme too: the marks follow on every opening
    connect(theme_menu_, &QMenu::aboutToShow, this, [this] { sync_theme_menu(); });
    connect(button(QStringLiteral("mode"), QStringLiteral("Light/dark"), "mdi2t-theme-light-dark",
                   QStringLiteral("Light / dark mode")),
            &QAction::triggered, this, [this] {
                themes::toggle();
                remember_theme();
            });
    connect(button(QStringLiteral("about"), QStringLiteral("About"), "mdi2i-information-variant",
                   QStringLiteral("About fileEm ") + qstr(std::string(app_info::version()))),
            &QAction::triggered, this, [this] { show_about(); });
}

void MainWindow::remember_theme() {
    services_->session->put("theme.name", std::string(theme::id(themes::family())));
    services_->session->put_bool("theme.dark", themes::dark());
}

void MainWindow::sync_theme_menu() {
    for (QAction* a : theme_menu_->actions()) {
        const QString name = a->objectName();
        if (name == QStringLiteral("theme-light")) {
            a->setChecked(!themes::dark());
        } else if (name == QStringLiteral("theme-dark")) {
            a->setChecked(themes::dark());
        } else if (!name.isEmpty()) {
            a->setChecked(name == QStringLiteral("theme-") + qstr(std::string(theme::id(themes::family()))));
        }
    }
}

QString MainWindow::about_text() {
    const QString os = QSysInfo::prettyProductName() + QStringLiteral(" (") + QSysInfo::currentCpuArchitecture() +
                       QLatin1Char(')');
    return qstr(app_info::about(qVersion(), os.toStdString()));
}

QDialog* MainWindow::show_about() {
    QDialog* d = dialogs::info(this, "About fileEm", "fileEm\n" + about_text().toStdString());
    d->setObjectName(QStringLiteral("about"));
    if (auto* column = qobject_cast<QVBoxLayout*>(d->layout())) {
        auto* icon = new QLabel(d);
        icon->setPixmap(themes::app_icon().pixmap(64, 64));
        column->insertWidget(0, icon, 0, Qt::AlignHCenter);
    }
    return d;
}

QMenu* MainWindow::view_menu() {
    view_menu_->clear();
    fill_menu(view_menu_, menu::view_items(tab() != nullptr ? tab()->view_id() : "details"), [this](const std::string& id) {
        if (tab() != nullptr && id.rfind("view:", 0) == 0) {
            tab()->set_view_id(id.substr(5));
        }
    });
    return view_menu_;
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
    const fs::path dir = t != nullptr ? t->current_dir() : fs::path();
    setWindowTitle(dir.empty() ? QStringLiteral("fileEm")
                               : qstr(fs_util::display_name(dir)) + QStringLiteral(" \u2014 fileEm"));
    update_bookmark_button();
    tab_selection_changed(active_, t);  // the preview follows the active tab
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

// ---- file commands ----

namespace {

bool exists_nofollow(const fs::path& p) {
    std::error_code ec;
    return fs::symlink_status(p, ec).type() != fs::file_type::not_found && !ec;
}

std::mutex g_name_hook_mutex;
MainWindow::NameJobHook g_name_hook;

/// Runs the test hook, first thing in a name job (before any file-system call).
void name_job_started(const fs::path& p) {
    MainWindow::NameJobHook hook;
    {
        const std::lock_guard lock(g_name_hook_mutex);
        hook = g_name_hook;
    }
    if (hook) {
        hook(p);
    }
}

/// What a New folder / New file / Rename job found: the name taken (the dialog stays open) or an error.
struct NameOutcome {
    bool taken = false;
    std::string error;  // empty: done
};

std::string taken_message(const std::string& name) {
    return "An item named \"" + name + "\" already exists.";
}

}  // namespace

bool MainWindow::mac_keys() {
    return ui::mac_keys::on();
}

void MainWindow::set_mac_keys_for_tests(std::optional<bool> on) {
    ui::mac_keys::set_for_tests(on);
}

void MainWindow::set_name_job_hook_for_tests(NameJobHook hook) {
    const std::lock_guard lock(g_name_hook_mutex);
    g_name_hook = std::move(hook);
}

ops::Handle MainWindow::run_operation(ops::Kind kind, const std::vector<fs::path>& sources, const fs::path& target,
                                      std::function<void(const ops::Handle&)> finished) {
    if (sources.empty()) {
        return {};
    }
    // the operation ends later (the timer polls it), after the handle is stored here
    auto handle = std::make_shared<ops::Handle>();
    *handle = operations_->run(kind, sources, target,
                               [this, handle, finished = std::move(finished)](const std::set<fs::path>& dirs) {
                                   refresh_dirs(dirs);
                                   if (finished && handle->valid()) {
                                       finished(*handle);
                                   }
                               });
    return *handle;
}

// ---- drag and drop ----

void MainWindow::drop(const std::vector<fs::path>& files, const fs::path& target) {
    // never a dialog inside the drop event: ask once the drag is over
    after_drag(drag::current(), [this, files, target] { move_or_copy(files, target); });
}

void MainWindow::after_drag(DragGesture* source, std::function<void()> then) {
    if (source == nullptr || source->finished()) {
        // a drag from another application only needs the current event to end
        QTimer::singleShot(0, this, std::move(then));
        return;
    }
    // Our own drag: its event loop holds the mouse grab until QDrag::exec returned, and a dialog opened
    // before that takes keys but no mouse clicks (pressing Move did nothing). So wait for the source's
    // end, and ask anyway after a timeout in case it never reports it (the source widget may be gone).
    auto once = std::make_shared<std::function<void()>>(std::move(then));
    const auto run = [this, once] {
        if (*once) {
            auto fn = std::move(*once);
            *once = nullptr;
            QTimer::singleShot(0, this, std::move(fn));  // after the drag's event loop has returned
        }
    };
    connect(source, &DragGesture::done, this, run);
    QTimer::singleShot(drag_done_timeout_, Qt::PreciseTimer, this, run);
}

void MainWindow::move_or_copy(const std::vector<fs::path>& files, const fs::path& target) {
    if (files.empty() || target.empty()) {
        return;
    }
    QDialog* d = dialogs::move_or_copy(this, describe(files), target, [this, files, target](bool move) {
        run_operation(move ? ops::Kind::Move : ops::Kind::Copy, files, target);
    });
    set_dialog_icon(d, operation_icon(ops::Kind::Move));
}

void MainWindow::refresh_dirs(const std::set<fs::path>& dirs) {
    // every tab and tree of both sides that shows one of the folders (the watcher is slow on some systems)
    for (const fs::path& d : dirs) {
        left_->refresh_dir(d);
        right_->refresh_dir(d);
    }
}

void MainWindow::show_created(const fs::path& dir, const fs::path& item) {
    FileTab* t = tab();
    if (t != nullptr && t->current_dir() == dir) {
        t->refresh(item);
    }
    for (ExplorerSide* side : {left_, right_}) {
        for (FileTab* other : side->tabs()) {
            if (other != t && !other->current_dir().empty() && other->current_dir() == dir) {
                other->refresh();
            }
        }
        side->tree().refresh_dir(dir);
    }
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
    // the free name, the check and the change touch the file system: in jobs (a hung mount must not freeze the window)
    const fs::path proposal = dir / fs_util::from_utf8(folder ? "New folder" : "New text file.txt");
    QPointer<MainWindow> self(this);
    const auto ask = [self, dir, folder](const std::string& initial) {
        if (!self) {
            return;
        }
        --self->name_jobs_;
        self->ask_new_name(dir, folder, initial);
    };
    ++name_jobs_;
    services_->jobs.io(
        [proposal](std::stop_token) {
            name_job_started(proposal);
            return fs_util::display_name(fs_util::unique_name(proposal, false));
        },
        ask, [ask, proposal](const std::string&) { ask(fs_util::display_name(proposal)); });
}

void MainWindow::ask_new_name(const fs::path& dir, bool folder, const std::string& initial) {
    const std::string title = folder ? "New folder" : "New text file";
    QPointer<MainWindow> self(this);
    dialogs::ask_name_async(
        this, title, folder ? "Folder name:" : "File name:", initial,
        [self, dir, folder, title](const std::string& name, const dialogs::NameDone& done) {
            if (!self) {
                done(std::nullopt);
                return;
            }
            const fs::path created = dir / fs_util::from_utf8(name);
            const auto finish = [self, done, dir, created, name, title](const NameOutcome& r) {
                if (self) {
                    --self->name_jobs_;
                }
                done(r.taken ? std::optional<std::string>(taken_message(name)) : std::nullopt);
                if (!self || r.taken) {
                    return;
                }
                if (r.error.empty()) {
                    self->show_created(dir, created);
                } else {
                    dialogs::error(self, title, "Cannot create \"" + name + "\":\n" + r.error);
                }
            };
            ++self->name_jobs_;
            self->services_->jobs.io(
                [created, folder](std::stop_token) {
                    name_job_started(created);
                    NameOutcome r;
                    if (exists_nofollow(created)) {
                        r.taken = true;
                        return r;
                    }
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
                    if (!ok) {
                        r.error = ec ? ec.message() : "it exists";
                    }
                    return r;
                },
                finish, [finish](const std::string& message) { finish(NameOutcome{false, message}); });
        });
}

void MainWindow::rename_selection() {
    const std::vector<fs::path> sel = tab()->selected_paths();
    if (sel.size() == 1) {
        rename(sel[0]);
    }
}

void MainWindow::rename(const fs::path& src, std::function<void(const fs::path&, const fs::path&)> on_renamed,
                        QWidget* owner) {
    const std::string old_name = fs_util::display_name(src);
    QPointer<QWidget> over(owner != nullptr ? owner : this);
    QPointer<MainWindow> self(this);
    dialogs::ask_name_async(
        over, "Rename", "New name:", old_name,
        [self, src, old_name, over, on_renamed = std::move(on_renamed)](const std::string& name,
                                                                         const dialogs::NameDone& done) {
            if (!self || name == old_name) {
                done(std::nullopt);
                return;
            }
            const fs::path target = src.parent_path() / fs_util::from_utf8(name);
            const auto finish = [self, done, src, target, old_name, name, over, on_renamed](const NameOutcome& r) {
                if (self) {
                    --self->name_jobs_;
                }
                done(r.taken ? std::optional<std::string>(taken_message(name)) : std::nullopt);
                if (!self || r.taken) {
                    return;
                }
                self->renamed(src, target, old_name, r.error, over ? over.data() : self.data(), on_renamed);
            };
            ++self->name_jobs_;
            // Windows: a watched folder inside (a tab's, an open tree branch's) blocks the rename; released in the job
            // and given back there (watching the folders again touches the file system too)
            self->services_->jobs.io(
                [src, target, name](std::stop_token) {
                    name_job_started(src);
                    NameOutcome r;
                    std::error_code ec;
                    const bool exists = exists_nofollow(target);
                    const bool same = exists && fs::equivalent(src, target, ec);
                    if (exists && !same) {
                        r.taken = true;
                        return r;
                    }
                    if (same) {
                        // a case-only rename on a case-insensitive file system: through a free name
                        const fs::path tmp =
                            fs_util::unique_name(src.parent_path() / fs_util::from_utf8(name + ".renaming"), false);
                        fs::rename(src, tmp, ec);
                        if (!ec) {
                            fs::rename(tmp, target, ec);
                        }
                    } else {
                        fs::rename(src, target, ec);
                    }
                    if (ec) {
                        r.error = ec.message();
                    }
                    return r;
                },
                finish, [finish](const std::string& message) { finish(NameOutcome{false, message}); });
        });
}

void MainWindow::renamed(const fs::path& src, const fs::path& target, const std::string& old_name,
                         const std::string& error, QWidget* parent,
                         const std::function<void(const fs::path&, const fs::path&)>& on_renamed) {
    services_->watcher.note("rename " + fs_util::to_utf8(src) + ": " + (error.empty() ? "ok" : error));
    if (!error.empty()) {
        dialogs::error(parent, "Rename", "Cannot rename \"" + old_name + "\":\n" + error);
        return;
    }
    // tabs (of both sides) inside a renamed folder follow it, and so do the bookmarks
    for (ExplorerSide* side : {left_, right_}) {
        for (FileTab* t : side->tabs()) {
            const fs::path cur = t->current_dir();
            if (!cur.empty() && fs_util::is_same_or_inside(cur, src)) {
                t->navigate_to(cur == src ? target : target / cur.lexically_relative(src));
            }
        }
    }
    bookmarks_->relocate(src, target);
    show_created(src.parent_path(), target);
    if (on_renamed) {
        on_renamed(src, target);
    }
}

void MainWindow::delete_selection(bool permanent) {
    delete_paths(tab()->selected_paths(), permanent);
}

void MainWindow::delete_paths(const std::vector<fs::path>& paths, bool permanent, QWidget* owner,
                              std::function<void()> ended) {
    if (paths.empty()) {
        return;
    }
    const bool trash = !permanent && services_->trash && services_->trash->supported();
    const std::string what = describe(paths);
    const std::string question =
        trash ? "Move " + what + " to the Trash?" : "Permanently delete " + what + "?\n\nThis cannot be undone.";
    QDialog* d = dialogs::confirm(owner != nullptr ? owner : this, trash ? "Move to Trash" : "Delete permanently", question,
                     trash ? "Move to Trash" : "Delete", [this, paths, trash, ended = std::move(ended)] {
                         run_operation(trash ? ops::Kind::Trash : ops::Kind::Delete, paths, {},
                                       [ended](const ops::Handle&) {
                                           if (ended) {
                                               ended();
                                           }
                                       });
                     });
    set_dialog_icon(d, operation_icon(trash ? ops::Kind::Trash : ops::Kind::Delete));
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
    return left_->busy() || right_->busy() || operations_running() || name_jobs_ > 0;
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
    s.put_bool("dual", dual_);
    remember_theme();
    if (dual_ && !sides_split_pending_) {
        const QList<int> sizes = sides_->sizes();
        if (sizes.size() == 2 && sizes[0] + sizes[1] > 0) {
            s.put_double("split.sides", static_cast<double>(sizes[0]) / (sizes[0] + sizes[1]));
        }
    }
    preview_->save(s);
    if (outer_->count() > 1 && !preview_split_pending_) {
        const QList<int> sizes = outer_->sizes();
        if (sizes.size() == 2 && sizes[0] + sizes[1] > 0) {
            s.put_double("split.preview", static_cast<double>(sizes[0]) / (sizes[0] + sizes[1]));
        }
    }
    left_->save(s);
    right_->save(s);
}

void MainWindow::save_session() {
    collect_session();
    services_->session->save();
}

void MainWindow::closeEvent(QCloseEvent* event) {
    if (!discard_edits_confirmed_ && preview_->has_unsaved_edits()) {
        // the quick edit in the preview is never dropped without asking
        event->ignore();
        dialogs::confirm(this, "Unsaved changes",
                         "Your changes to " + (preview_->shown() ? preview_->shown()->name() : std::string("a file")) +
                             " in the preview are not saved.\n\nDiscard them and quit?",
                         "Discard and quit", [this] {
                             discard_edits_confirmed_ = true;
                             preview_->pane().discard_edit();
                             close();
                         });
        return;
    }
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
    for (const QPointer<SearchWindow>& w : searches_) {
        if (w) {
            w->close();
        }
    }
    if (bookmarks_window_) {
        bookmarks_window_->close();
    }
    if (base64_window_) {
        base64_window_->close();
    }
    operations_->hide_progress();
    preview_->hide_for_exit();
}

void MainWindow::prepare_abandon() {
    autosave_->stop();
    autosave_->wait_for_tick_write();
}

void MainWindow::ask_quit_with_operations() {
    const std::size_t n = operations_->running_count();
    const std::string what = n == 1 ? "An operation is" : std::to_string(n) + " operations are";
    quit_dialog_ = dialogs::confirm(
        this, "Operations running",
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

// ---- ending the process ----

void MainWindow::terminate() {
    if (quit_confirmed_) {
        return;
    }
    save_session();  // first, whatever happens next
    if (quit_dialog_) {
        quit_dialog_->reject();  // the question is moot; a "Stop and quit" after it must not stretch the bound
    }
    const auto finish = [this](bool all_stopped) {
        abandoned_ = !all_stopped;
        quit_confirmed_ = true;
        close();
    };
    if (operations_running()) {
        stopping_ = true;
        centralWidget()->setEnabled(false);
        // they clean their temp files up first; also while the user's own "Stop and quit" waits (re-armed: 3 s)
        // one bound for all signals: a later one re-arms with what is left of the first deadline
        const auto now = std::chrono::steady_clock::now();
        if (!terminate_deadline_) {
            terminate_deadline_ = now + terminate_timeout_;
        }
        operations_->cancel_all(
            std::max(std::chrono::milliseconds(0),
                     std::chrono::duration_cast<std::chrono::milliseconds>(*terminate_deadline_ - now)),
            finish);
    } else {
        finish(true);
    }
}

void MainWindow::end_session() {
    save_session();  // only: the session end can still be cancelled by the user or another program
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

// ---- commands the menus use ----

void MainWindow::compress(const std::vector<fs::path>& paths) {
    if (paths.empty() || !paths[0].has_parent_path()) {
        return;
    }
    const fs::path dir = paths[0].parent_path();
    run_operation(ops::Kind::Compress, paths, dir, [this, dir](const ops::Handle& op) {
        if (op.state() == ops::State::Succeeded && op.result()) {
            show_created(dir, *op.result());
        }
    });
}

void MainWindow::extract(const fs::path& archive, bool to_folder) {
    if (!archive.has_parent_path()) {
        return;
    }
    const fs::path dir = archive.parent_path();
    run_operation(to_folder ? ops::Kind::ExtractToFolder : ops::Kind::Extract, {archive}, dir,
                  [this, dir](const ops::Handle& op) {
                      if (op.state() == ops::State::Succeeded && op.result()) {
                          show_created(dir, *op.result());
                      }
                  });
}

void MainWindow::extract_entries(const fs::path& archive, const std::vector<std::string>& entries,
                                 const fs::path& target) {
    if (entries.empty() || target.empty()) {
        return;
    }
    auto handle = std::make_shared<ops::Handle>();
    *handle = operations_->run(
        ops::Kind::Extract, {archive}, target,
        [this, handle, target](const std::set<fs::path>& dirs) {
            refresh_dirs(dirs);
            if (handle->valid() && handle->state() == ops::State::Succeeded && handle->result()) {
                show_created(target, *handle->result());
            }
        },
        [entries](ops::FileOperation& op) { op.set_archive_entries(entries); });
}

void MainWindow::copy_paths(const std::vector<fs::path>& paths) {
    std::vector<std::string> lines;
    for (const fs::path& p : paths) {
        lines.push_back(fs_util::to_utf8(p));
    }
    services_->clipboard.put_text(platform::clipboard::paths_text(lines));
}

void MainWindow::open_terminal(const fs::path& dir) {
    if (!dir.empty()) {
        services_->shell.open_terminal(dir, [this](const std::string& m) { dialogs::error(this, "Open in terminal", m); });
    }
}

void MainWindow::run_command(const fs::path& dir, const std::vector<fs::path>& files) {
    if (dir.empty()) {
        return;
    }
    std::string message = "Runs in " + fs_util::to_utf8(dir) + " with /bin/sh.";
    if (!files.empty()) {
        message += files.size() == 1 ? " The selected item is passed as \"$@\"" :
                                       " The " + std::to_string(files.size()) + " selected items are passed as \"$@\"";
        message += " (added at the end unless the command uses $@ or $1 …).";
    }
    dialogs::ask_command(this, message, run_history_->items(), services_->session->get_bool("run.terminal", false),
                         [this, dir, files](const std::string& command, bool in_terminal) {
                             run_history_->add(command);
                             services_->session->put_bool("run.terminal", in_terminal);
                             services_->shell.run_command(dir, command, files, in_terminal,
                                                          [this](const std::string& m) {
                                                              dialogs::error(this, "Run command", m);
                                                          });
                         });
}

void MainWindow::reveal(const fs::path& p) {
    services_->shell.reveal(p, [this](const std::string& m) {
        dialogs::error(this, "Show in " + platform::Shell::file_manager_name(), m);
    });
}

void MainWindow::toggle_bookmark(const fs::path& dir) {
    if (dir.empty()) {
        return;
    }
    if (bookmarks_->contains(dir)) {
        bookmarks_->remove(dir);
    } else {
        bookmarks_->add(dir);
    }
}

void MainWindow::rename_bookmark(const fs::path& dir, QWidget* owner) {
    const auto b = bookmarks_->find(dir);
    if (!b) {
        return;
    }
    dialogs::ask_text(owner != nullptr ? owner : this, "Rename bookmark", "Name:", b->name,
                      [this, dir](const std::string& name) { bookmarks_->rename(dir, name); });
}

void MainWindow::open_bookmark(const fs::path& dir) {
    FileTab* t = tab();
    t->navigate_to(dir);
    activateWindow();
    t->focus_table();
}

BookmarksWindow* MainWindow::bookmarks_window() const {
    return bookmarks_window_.data();
}

Base64Window* MainWindow::base64_window() const {
    return base64_window_.data();
}

Base64Window* MainWindow::open_base64() {
    if (!base64_window_) {
        base64_window_ = new Base64Window(this);
    }
    base64_window_->show();
    base64_window_->raise();
    base64_window_->activateWindow();
    return base64_window_;
}

BookmarksWindow* MainWindow::manage_bookmarks() {
    if (!bookmarks_window_) {
        bookmarks_window_ = new BookmarksWindow(*this, *services_, *bookmarks_);
    }
    bookmarks_window_->show();
    bookmarks_window_->raise();
    bookmarks_window_->activateWindow();
    return bookmarks_window_;
}

void MainWindow::update_bookmark_button() {
    QAction* a = toolbar_action(QStringLiteral("bookmark"));
    if (a == nullptr) {
        return;
    }
    const FileTab* t = tab();
    const bool marked = t != nullptr && !t->current_dir().empty() && bookmarks_ != nullptr &&
                        bookmarks_->contains(t->current_dir());
    const mdi::Name icon = marked ? mdi::Name("mdi2b-bookmark") : mdi::Name("mdi2b-bookmark-outline");
    a->setIcon(mdi::toolbar_icon(icon));
    a->setToolTip(marked ? QStringLiteral("Remove bookmark (Ctrl+D)") : QStringLiteral("Bookmark this folder (Ctrl+D)"));
    mark_icon(toolbar_, a, icon);
}

void MainWindow::bookmarks_changed() {
    if (left_ == nullptr) {
        return;  // going away
    }
    update_bookmark_button();
    std::vector<std::pair<fs::path, std::string>> items;
    for (const Bookmark& b : bookmarks_->items()) {
        items.emplace_back(b.path, b.name);
    }
    left_->tree().sync_bookmarks(items);
    right_->tree().sync_bookmarks(items);
    if (bookmarks_window_) {
        bookmarks_window_->reload();
    }
}

namespace {
std::int64_t now_seconds() {
    return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
}
}  // namespace

void MainWindow::run_recent_command(const std::string& id, ExplorerSide* side, const fs::path& file) {
    if (id == "recent-clear") {
        recent_->clear(now_seconds());
        recent_changed();
        return;
    }
    if (file.empty()) {
        return;
    }
    if (side != nullptr) {
        set_active_side(side);
    }
    if (id == "recent-open") {
        open_file(file, [this, file](const std::string& m) {
            dialogs::error(this, "Open", "Cannot open " + fs_util::to_utf8(file.filename()) + ":\n" + m);
        });
    } else if (id == "recent-show") {
        tab()->show_item(file);
    } else if (id == "terminal") {
        open_terminal(file.parent_path());
    } else if (id == "recent-remove") {
        recent_->remove(file);
        recent_changed();
    } else {
        run_common_command(id, {file});  // Copy path, Properties
    }
}

void MainWindow::recent_changed() {
    if (left_ == nullptr) {
        return;  // going away
    }
    const std::vector<fs::path> shown = recent_->merged(system_recent_);
    left_->tree().sync_recent(shown);
    right_->tree().sync_recent(shown);
}

void MainWindow::load_system_recent() {
    if (recent_reading_) {
        return;  // one read at a time
    }
    recent_reading_ = true;
    QPointer<MainWindow> self(this);
    recent_job_ = services_->jobs.io([](std::stop_token) { return platform::recent_system::read(); },
                                     [self](std::vector<RecentEntry> entries) {
                                         if (!self) {
                                             return;
                                         }
                                         self->recent_reading_ = false;
                                         if (entries != self->system_recent_) {
                                             self->system_recent_ = std::move(entries);
                                             self->recent_changed();
                                         }
                                     },
                                     [self](const std::string&) {  // no list: the section keeps fileEm's own
                                         if (self) {
                                             self->recent_reading_ = false;
                                         }
                                     });
}

void MainWindow::open_file(const fs::path& file, std::function<void(const std::string&)> on_error) {
    services_->shell.open(file, std::move(on_error));
    recent_->add(file, now_seconds());
    recent_changed();
}

// ---- drives ----

void MainWindow::start_volumes(platform::volumes::VolumeMonitor::Lister lister, std::chrono::milliseconds interval) {
    volumes_.reset();  // a poll in flight never reports
    volumes_ = std::make_unique<platform::volumes::VolumeMonitor>(services_->jobs, std::move(lister), interval);
    volumes_->start([this](const std::vector<platform::Volume>& vols) {
        left_->tree().sync_volumes(vols);
        right_->tree().sync_volumes(vols);
    });
}

void MainWindow::set_volume_lister(platform::volumes::VolumeMonitor::Lister lister, std::chrono::milliseconds interval) {
    start_volumes(std::move(lister), interval);
}

bool MainWindow::is_ejecting(const fs::path& root) const {
    return ejecting_.count(root) > 0;
}

bool MainWindow::on_ejecting_drive(const fs::path& dir) const {
    return on_any(dir, std::vector<fs::path>(ejecting_.begin(), ejecting_.end()));
}

void MainWindow::ejecting_changed() {
    if (left_ != nullptr) {
        left_->tree().ejecting_changed();
        right_->tree().ejecting_changed();
    }
}

void MainWindow::eject_finished(const std::vector<fs::path>& roots) {
    for (const fs::path& r : roots) {
        ejecting_.erase(r);
    }
    ejecting_changed();
}

void MainWindow::eject(const fs::path& root, const std::string& label) {
    if (root.empty() || is_ejecting(root)) {
        return;
    }
    ejecting_.insert(root);
    ejecting_changed();
    eject_jobs_.erase(std::remove_if(eject_jobs_.begin(), eject_jobs_.end(), [](const JobHandle& j) { return j.finished(); }),
                      eject_jobs_.end());
    const std::shared_ptr<DriveEjector> ejector = ejector_;
    const auto failed = [this, label](const std::vector<fs::path>& roots, const std::string& reason) {
        eject_finished(roots);
        dialogs::error(this, "Eject", "Cannot eject \"" + label + "\":\n" + reason);
    };
    eject_jobs_.push_back(services_->jobs.io(
        [ejector, root](std::stop_token) {
            std::vector<fs::path> roots = ejector->drive(root);
            if (roots.empty()) {
                roots.push_back(root);
            }
            return roots;
        },
        [this, root, label, ejector, failed](std::vector<fs::path> roots) {
            for (const ops::Handle& op : operations_->running()) {
                bool uses = on_any(op.target_dir(), roots);
                for (const fs::path& src : op.sources()) {
                    uses = uses || on_any(src, roots);
                }
                if (uses) {
                    eject_finished({root});
                    dialogs::error(this, "Eject",
                                   "\"" + label +
                                       "\" is in use by a running file operation.\nWait for it to finish or cancel it, "
                                       "then try again.");
                    return;
                }
            }
            ejecting_.insert(roots.begin(), roots.end());
            ejecting_changed();  // the trees stop watching there
            std::vector<QPointer<FileTab>> leaving;
            for (ExplorerSide* side : {left_, right_}) {
                for (FileTab* t : side->tabs()) {
                    if (on_any(t->current_dir(), roots)) {
                        t->navigate_to(os::home());  // an open folder (its listing, its watch) keeps the drive busy
                        leaving.emplace_back(t);
                    }
                }
            }
            when_left(std::move(leaving), roots, 50, [this, roots, label, ejector, failed] {
                eject_jobs_.push_back(services_->jobs.io(
                    [ejector, roots](std::stop_token stop) {
                        ejector->eject(roots, stop);
                        return true;
                    },
                    [this, roots, label](bool) {
                        eject_finished(roots);
                        volumes_->poll_now();
                        std::string what;
                        if (roots.size() == 1) {
                            what = "\"" + label + "\"";
                        } else {
                            for (const fs::path& r : roots) {
                                what += (what.empty() ? "" : " and ") + ("\"" + fs_util::display_name(r) + "\"");
                            }
                            what = "The drive with " + what;
                        }
                        dialogs::info(this, "Eject", what + " can now be safely removed.");
                    },
                    [roots, failed](const std::string& reason) { failed(roots, reason); }));
            });
        },
        [root, failed](const std::string& reason) { failed({root}, reason); }));
}

void MainWindow::when_left(std::vector<QPointer<FileTab>> tabs, std::vector<fs::path> roots, int tries,
                           std::function<void()> then) {
    const bool gone = std::none_of(tabs.begin(), tabs.end(),
                                   [&](const QPointer<FileTab>& t) { return t && on_any(t->current_dir(), roots); });
    if (gone || tries <= 0) {
        then();
        return;
    }
    QTimer::singleShot(100, this, [this, tabs = std::move(tabs), roots = std::move(roots), tries, then = std::move(then)] {
        when_left(tabs, roots, tries - 1, then);
    });
}

// ---- context menus ----

menu::Environment MainWindow::menu_environment(bool bookmarked) const {
    menu::Environment env;
    env.can_paste = services_->clipboard.has_files();
    env.dual = dual_;
    env.trash = services_->trash && services_->trash->supported();
    env.file_manager = platform::Shell::file_manager_name();
    env.bookmarked = bookmarked;
    return env;
}

menu::Items MainWindow::file_menu_items(FileTab* t) {
    const std::vector<FileEntry> entries = t->selected_entries();
    if (entries.empty()) {
        const fs::path& dir = t->current_dir();
        menu::BackgroundState state;
        state.show_hidden = show_hidden_;
        const columns::Sort& sort = t->table()->sort();
        state.sort_id = sort.column ? columns::info(*sort.column).id : "";
        state.ascending = sort.ascending;
        state.view_id = t->view_id();
        return menu::background_menu(dir, state, menu_environment(!dir.empty() && bookmarks_->contains(dir)));
    }
    std::vector<menu::Target> selection;
    for (const FileEntry& e : entries) {
        selection.push_back({e.path(), e.is_directory()});
    }
    const bool dir_bookmarked = entries.size() == 1 && entries[0].is_directory() && bookmarks_->contains(entries[0].path());
    return menu::file_menu(selection, t->current_dir(), menu_environment(dir_bookmarked));
}

menu::Items MainWindow::tree_menu_items(const TreeNode* node) {
    if (node == nullptr) {
        return {};
    }
    if (node == left_->tree().tree_model().bookmarks_header() || node == right_->tree().tree_model().bookmarks_header()) {
        return menu::bookmarks_header_menu();
    }
    if (node == left_->tree().tree_model().recent_header() || node == right_->tree().tree_model().recent_header()) {
        return menu::recent_header_menu();
    }
    if (node->kind == TreeNode::Kind::Recent) {
        return menu::recent_file_menu();
    }
    if (node->path.empty()) {
        return {};
    }
    menu::TreeTarget target;
    target.path = node->path;
    target.kind = node->kind == TreeNode::Kind::Quick      ? menu::TreeKind::Quick
                  : node->kind == TreeNode::Kind::Volume   ? menu::TreeKind::Volume
                  : node->kind == TreeNode::Kind::Bookmark ? menu::TreeKind::Bookmark
                                                           : menu::TreeKind::Folder;
    target.ejectable = node->ejectable;
    target.ejecting = is_ejecting(node->path);
    if (target.kind == menu::TreeKind::Bookmark) {
        const auto& all = bookmarks_->items();
        const auto it = std::find_if(all.begin(), all.end(), [&](const Bookmark& b) { return b.path == node->path; });
        target.first_bookmark = it == all.begin();
        target.last_bookmark = it == all.end() || it + 1 == all.end();
    }
    return menu::tree_menu(target, menu_environment(bookmarks_->contains(node->path)));
}

QMenu* MainWindow::build_file_menu(FileTab* t) {
    const menu::Items items = file_menu_items(t);
    std::vector<fs::path> sel = t->selected_paths();
    const std::vector<FileEntry> entries = t->selected_entries();
    const bool single_dir = entries.size() == 1 && entries[0].is_directory();
    sel.clear();
    for (const FileEntry& e : entries) {
        sel.push_back(e.path());  // in list order, like the menu's own reading of the selection
    }
    QPointer<FileTab> tab(t);
    const fs::path dir = t->current_dir();
    return render_menu(this, items, [this, tab, sel, single_dir, dir](const std::string& id) {
        if (tab) {
            run_file_command(id, tab, sel, single_dir, dir);
        }
    });
}

QMenu* MainWindow::build_tree_menu(ExplorerSide* side, TreeNode* node) {
    const menu::Items items = tree_menu_items(node);
    if (items.empty()) {
        return nullptr;
    }
    QPointer<ExplorerSide> guard(side);
    const fs::path dir = node->path;
    const std::string label = node->label;
    const bool recent = node->kind == TreeNode::Kind::Recent || node == side->tree().tree_model().recent_header();
    return render_menu(this, items, [this, guard, dir, label, recent](const std::string& id) {
        if (recent) {
            run_recent_command(id, guard, dir);
        } else if (id == "eject") {
            eject(dir, label);
        } else if (guard) {
            run_tree_command(id, guard, dir);
        }
    });
}

bool MainWindow::run_common_command(const std::string& id, const std::vector<fs::path>& paths) {
    if (id == "cut" || id == "copy") {
        clipboard_put(paths, id == "cut");
    } else if (id == "duplicate") {
        duplicate(paths);
    } else if (id == "compress") {
        compress(paths);
    } else if (id == "rename") {
        if (paths.size() == 1) {
            rename(paths[0]);
        }
    } else if (id == "trash" || id == "delete") {
        delete_paths(paths, id == "delete");
    } else if (id == "copy-path") {
        copy_paths(paths);
    } else if (id == "properties") {
        show_properties(paths);
    } else {
        return false;
    }
    return true;
}

void MainWindow::run_file_command(const std::string& id, FileTab* t, const std::vector<fs::path>& sel, bool single_dir,
                                  const fs::path& dir) {
    if (ExplorerSide* side = side_of(t); side != nullptr) {
        set_active_side(side);  // the commands below act on the side the menu was opened in
    }
    if (sel.empty()) {  // the folder's own menu
        if (id == "paste") {
            paste_into(dir);
        } else if (id == "hidden") {
            toggle_hidden();
        } else if (id == "refresh") {
            refresh_active();
        } else if (id == "new-folder") {
            new_folder_in(dir);
        } else if (id == "new-file") {
            new_file_in(dir);
        } else if (id == "terminal") {
            open_terminal(dir);
        } else if (id == "run-command") {
            run_command(dir, {});
        } else if (id == "search") {
            search(dir);
        } else if (id == "open-folder") {
            services_->shell.open(dir, [this](const std::string& m) { dialogs::error(this, "Open", m); });
        } else if (id == "bookmark-add" || id == "bookmark-remove") {
            toggle_bookmark(dir);
        } else if (id == "copy-path" || id == "properties") {
            run_common_command(id, {dir});
        } else if (id.rfind("sort:", 0) == 0 || id == "sort-ascending" || id == "sort-descending") {
            t->run_sort_command(id);
        } else if (id.rfind("view:", 0) == 0) {
            t->set_view_id(id.substr(5));
        }
        return;
    }
    if (id == "open") {
        open_selection();
    } else if (id == "open-new-tab") {
        side_of(t)->new_tab(sel[0], true);
    } else if (id == "open-other-side") {
        open_in_other_side(sel[0]);
    } else if (id == "terminal") {
        open_terminal(single_dir ? sel[0] : dir);
    } else if (id == "run-command") {
        run_command(dir, sel);
    } else if (id == "reveal") {
        reveal(sel[0]);
    } else if (id == "search") {
        search(sel[0]);
    } else if (id == "paste-into") {
        paste_into(sel[0]);
    } else if (id == "paste") {
        paste_into(dir);
    } else if (id == "copy-other" || id == "move-other") {
        transfer_to_other(sel, id == "move-other");
    } else if (id == "extract-here" || id == "extract-folder") {
        extract(sel[0], id == "extract-folder");
    } else if (id == "bookmark-add" || id == "bookmark-remove") {
        toggle_bookmark(sel[0]);
    } else {
        run_common_command(id, sel);
    }
}

void MainWindow::run_tree_command(const std::string& id, ExplorerSide* side, const fs::path& dir) {
    set_active_side(side);
    if (id == "open") {
        side->active_tab()->navigate_to(dir);
    } else if (id == "open-new-tab") {
        side->new_tab(dir, true);
    } else if (id == "open-other-side") {
        open_in_other_side(dir);
    } else if (id == "terminal") {
        open_terminal(dir);
    } else if (id == "run-command") {
        run_command(dir, {});
    } else if (id == "reveal") {
        reveal(dir);
    } else if (id == "search") {
        search(dir);
    } else if (id == "paste-into") {
        paste_into(dir);
    } else if (id == "new-folder") {
        new_folder_in(dir);
    } else if (id == "new-file") {
        new_file_in(dir);
    } else if (id == "bookmark-add" || id == "bookmark-remove") {
        toggle_bookmark(dir);
    } else if (id == "bookmark-rename") {
        rename_bookmark(dir);
    } else if (id == "bookmark-up" || id == "bookmark-down") {
        bookmarks_->move(dir, id == "bookmark-up" ? -1 : 1);
    } else if (id == "bookmarks-manage") {
        manage_bookmarks();
    } else if (id == "extract-here" || id == "extract-folder") {
        extract(dir, id == "extract-folder");
    } else {
        run_common_command(id, {dir});
    }
}

}  // namespace fileem::ui
