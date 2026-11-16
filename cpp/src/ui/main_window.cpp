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

#include "core/os.h"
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

bool MainWindow::busy() const {
    return left_->active_tab()->busy() || left_->tree().busy();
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
    save_session();
    QMainWindow::closeEvent(event);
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
    static_cast<void>(in_tree);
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
        } else if ((alt && key == Qt::Key_Left) || (shortcut && key == Qt::Key_BracketLeft)) {
            action = [this] { tab()->back(); };
        } else if ((alt && key == Qt::Key_Right) || (shortcut && key == Qt::Key_BracketRight)) {
            action = [this] { tab()->forward(); };
        } else if ((alt && key == Qt::Key_Up) || (in_list && key == Qt::Key_Backspace && !shortcut)) {
            action = [this] { tab()->up(); };
        } else if (in_list && shortcut && !alt && key == Qt::Key_A) {
            action = [this] { select_all(); };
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
