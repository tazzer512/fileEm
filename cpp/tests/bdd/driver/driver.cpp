#include "driver.h"

#include <QApplication>
#include <QContextMenuEvent>
#include <QCoreApplication>
#include <QHeaderView>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPointer>
#include <QTimer>
#include <QMenu>
#include <QPlainTextEdit>
#include <QPoint>
#include <QPushButton>
#include <QThread>
#include <QWheelEvent>
#include <QWindow>
#include <QtTest/QTest>
#include <algorithm>
#include <map>
#include <stdexcept>

#include "core/os.h"
#include "core/text.h"
#include "ops/trash.h"
#include "platform/shell.h"
#include "ui/mac_keys.h"
#include "ui/dnd.h"
#include "ui/file_grid.h"
#include "ui/file_tab.h"
#include "ui/file_table.h"
#include "ui/folder_tree.h"
#include "ui/main_window.h"
#include "ui/preview_window.h"
#include "ui/qt_text.h"

namespace fileem::bdd {

namespace fs = std::filesystem;
using fileem::ui::FileTab;
using fileem::ui::FileTable;
using fileem::ui::FolderTree;
using fileem::ui::MainWindow;
using fileem::ui::TreeNode;

void ListingGate::release() {
    {
        const std::lock_guard lock(mutex);
        released = true;
    }
    cv.notify_all();
}

bool ListingGate::is_reached() {
    const std::lock_guard lock(mutex);
    return reached;
}

bool ListingGate::was_cancelled() {
    const std::lock_guard lock(mutex);
    return cancelled;
}

Driver::Driver() {
    ui::PreviewWindow::record_loads_for_tests(true);  // "were never loaded" reads the preview's log
}

Driver::~Driver() {
    for (auto& g : gates_) {
        g->release();  // never leave a listing job blocked
    }
    FileTab::set_after_listing(nullptr);
    window_.reset();
}

// ---- lifecycle ----

void Driver::edit_session(const fs::path& config_dir, const std::function<void(Session&)>& edit) {
    const auto session = Session::load(config_dir / "session.properties");
    edit(*session);
    session->save();
}

namespace {

/// The Trash of a system without one: Delete then asks to delete permanently.
class NoTrash final : public ops::trash::Backend {
public:
    bool supported() const override { return false; }
    bool move_all(const std::vector<fs::path>&) override { return false; }
    void move_one(const fs::path&) override { throw std::runtime_error("no Trash in tests"); }
};

}  // namespace

void Driver::set_trash(std::shared_ptr<ops::trash::Backend> backend) {
    main_window().services().trash = std::move(backend);
}

QDialog* Driver::dialog() {
    for (QWidget* w : QApplication::topLevelWidgets()) {
        auto* d = qobject_cast<QDialog*>(w);
        if (d != nullptr && d->isVisible() && d->objectName() == QStringLiteral("dialog")) {
            return d;
        }
    }
    return nullptr;
}

QDialog& Driver::wait_dialog() {
    wait_until([this] { return dialog() != nullptr; });
    QDialog* d = dialog();
    if (d == nullptr) {
        throw std::runtime_error("no dialog opened");
    }
    return *d;
}

void Driver::answer_dialog(const std::string& text) {
    QDialog& d = wait_dialog();
    auto* editor = d.findChild<QLineEdit*>(QStringLiteral("dialog-editor"));
    if (editor == nullptr) {
        throw std::runtime_error("the dialog has no name field");
    }
    const QString old = editor->text();
    const int start = editor->hasSelectedText() ? static_cast<int>(editor->selectionStart()) : 0;
    const int length =
        editor->hasSelectedText() ? static_cast<int>(editor->selectedText().size()) : static_cast<int>(old.size());
    editor->setText(old.left(start) + ui::qstr(text) + old.mid(start + length));
    click_dialog_button("OK");
}

void Driver::click_dialog_button(const std::string& text) {
    QDialog& d = wait_dialog();
    for (QPushButton* b : d.findChildren<QPushButton*>()) {
        if (b->text() == ui::qstr(text)) {
            b->click();
            QCoreApplication::processEvents();
            if (text != "Cancel") {  // Cancel starts nothing (and an operation may be held on purpose)
                wait_operations();
            }
            return;
        }
    }
    throw std::runtime_error("the dialog has no button \"" + text + "\"");
}

std::string Driver::dialog_error() {
    QDialog* d = dialog();
    auto* l = d != nullptr ? d->findChild<QLabel*>(QStringLiteral("dialog-error")) : nullptr;
    return l != nullptr && !l->isHidden() ? ui::utf8(l->text()) : std::string();
}

std::string Driver::dialog_text() {
    QDialog* d = dialog();
    if (d == nullptr) {
        return {};
    }
    QString all;
    for (QLabel* l : d->findChildren<QLabel*>()) {
        all += l->text() + QLatin1Char('\n');
    }
    for (QPlainTextEdit* e : d->findChildren<QPlainTextEdit*>()) {
        all += e->toPlainText() + QLatin1Char('\n');
    }
    return ui::utf8(all);
}

void Driver::wait_operations() {
    wait_until([this] { return window_ == nullptr || !window_->operations_running(); });
    wait_idle();
}

void Driver::start_main_window() {
    if (QCoreApplication::instance() == nullptr) {
        throw std::runtime_error("the driver needs a QApplication");
    }
    platform::Shell::clear_launched();
    window_ = std::make_unique<MainWindow>();
    window_->services().trash = std::make_shared<NoTrash>();
    shown_.clear();
    connect_window();
    window_->show();
    window_->activateWindow();
    window_->raise();
    wait_until([this] { return window_->isActiveWindow(); }, std::chrono::seconds(2));
    window_->tab()->focus_table();
}

void Driver::connect_window() {
    QObject::connect(window_->tab(), &FileTab::navigated, window_.get(),
                     [this](FileTab* t) { shown_.push_back(t->current_dir()); });
}

void Driver::stop() {
    window_.reset();  // saves the session
    for (auto& g : gates_) {
        g->release();
    }
}

void Driver::restart() {
    stop();
    start_main_window();
}

MainWindow& Driver::main_window() {
    if (!window_) {
        throw std::runtime_error("the main window is not started");
    }
    return *window_;
}

bool Driver::main_window_visible() const {
    return window_ && window_->isVisible();
}

FileTab& Driver::tab() {
    return *main_window().tab();
}

FileTable& Driver::table() {
    return *tab().table();
}

FolderTree& Driver::tree() {
    return main_window().left().tree();
}

Session& Driver::session() {
    return *main_window().services().session;
}

// ---- waiting ----

bool Driver::wait_until(const std::function<bool()>& condition, std::chrono::milliseconds timeout) {
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (true) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        if (condition()) {
            return true;
        }
        if (std::chrono::steady_clock::now() >= deadline) {
            return false;
        }
        QThread::msleep(1);  // yield between polls; the waiting itself is bounded by the condition
    }
}

void Driver::wait_idle() {
    if (!window_) {
        return;
    }
    wait_until([this] { return !window_->busy(); });
    for (int i = 0; i < 3; ++i) {  // results posted by the last jobs, timers of zero length
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    }
}

// ---- input ----

namespace {

Qt::Key key_named(const std::string& name) {
    static const std::map<std::string, Qt::Key> names = {
        {"Enter", Qt::Key_Return},
        {"Return", Qt::Key_Return},
        {"Escape", Qt::Key_Escape},
        {"Backspace", Qt::Key_Backspace},
        {"Space", Qt::Key_Space},
        {"Delete", Qt::Key_Delete},
        {"Tab", Qt::Key_Tab},
        {"Up", Qt::Key_Up},
        {"Down", Qt::Key_Down},
        {"Left", Qt::Key_Left},
        {"Right", Qt::Key_Right},
        {"Home", Qt::Key_Home},
        {"End", Qt::Key_End},
        {"Page Up", Qt::Key_PageUp},
        {"Page Down", Qt::Key_PageDown},
        {"Insert", Qt::Key_Insert},
        {"Period", Qt::Key_Period},
        {"Plus", Qt::Key_Plus},
        {"Minus", Qt::Key_Minus},
    };
    if (const auto it = names.find(name); it != names.end()) {
        return it->second;
    }
    if (name.size() >= 2 && name[0] == 'F' && std::all_of(name.begin() + 1, name.end(), ::isdigit)) {
        return static_cast<Qt::Key>(Qt::Key_F1 + std::stoi(name.substr(1)) - 1);
    }
    if (name.size() == 1) {
        const char c = name[0];
        if (c >= 'a' && c <= 'z') {
            return static_cast<Qt::Key>(Qt::Key_A + (c - 'a'));
        }
        return static_cast<Qt::Key>(std::toupper(static_cast<unsigned char>(c)));
    }
    throw std::runtime_error("unknown key \"" + name + "\"");
}

}  // namespace

void Driver::press(const std::string& keys) {
    press_in(main_window(), keys);
}

void Driver::press_in(QWidget& window, const std::string& keys) {
    Qt::KeyboardModifiers mods;
    std::string key = keys;
    for (;;) {
        const auto plus = key.find('+');
        if (plus == std::string::npos || plus == 0 || plus + 1 >= key.size()) {
            break;
        }
        const std::string part = key.substr(0, plus);
        if (part == "Ctrl") {
            mods |= Qt::ControlModifier;
        } else if (part == "Shift") {
            mods |= Qt::ShiftModifier;
        } else if (part == "Alt") {
            mods |= Qt::AltModifier;
        } else if (part == "Meta") {
            mods |= Qt::MetaModifier;
        } else {
            break;
        }
        key = key.substr(plus + 1);
    }
    QWindow* w = window.windowHandle();
    if (w == nullptr) {
        throw std::runtime_error("the window is not on screen");
    }
    const Qt::Key code = key_named(key);
    // The scenarios are written for Explorer's keyboard. On a Mac its Ctrl+arrows and Ctrl+Space are on the physical
    // Ctrl key (Qt's Meta there), while Ctrl in shortcuts (Ctrl+A, Ctrl+C) is Cmd (Qt's Control): see ui/mac_keys.
    if (fileem::ui::mac_keys::on() && (mods & Qt::ControlModifier)) {
        const QKeyEvent probe(QEvent::KeyPress, code,
                              (mods & ~Qt::KeyboardModifiers(Qt::ControlModifier)) | Qt::MetaModifier);
        if (fileem::ui::mac_keys::is_explorer_ctrl(probe)) {
            mods = probe.modifiers();
        }
    }
    QTest::keyClick(w, code, mods);
    QCoreApplication::processEvents();
}

void Driver::type(const std::string& text) {
    QWindow* w = main_window().windowHandle();
    for (const char c : text) {
        QTest::keyClick(w, c);
    }
    QCoreApplication::processEvents();
}

void Driver::click_at(QWidget* widget, const QPoint& pos, Qt::MouseButton button) {
    QTest::mouseClick(widget, button, Qt::NoModifier, pos);
    QCoreApplication::processEvents();
}

void Driver::send_mouse(QWidget* widget, QEvent::Type type, const QPoint& pos, Qt::MouseButton button,
                        Qt::MouseButtons buttons, Qt::KeyboardModifiers modifiers) {
    QMouseEvent e(type, pos, widget->mapToGlobal(pos), button, buttons, modifiers);
    QCoreApplication::sendEvent(widget, &e);
}

void Driver::drag(QWidget* source, const QPoint& from, QWidget* target, const QPoint& to,
                  Qt::KeyboardModifiers modifiers) {
    // The offscreen platform has no drag loop of its own: the executor stands in for it, delivering the
    // events the platform would (enter, move, drop) to the widget under the mouse, inside the drag like the
    // real thing. The source starts the drag from a real press and a move past the threshold.
    QPointer<QWidget> target_widget(target);
    fileem::ui::drag::set_executor([target_widget, to, modifiers](QDrag* drag) {
        const Qt::DropActions actions = Qt::CopyAction | Qt::MoveAction;
        if (target_widget == nullptr) {
            return;
        }
        const QMimeData* mime = drag->mimeData();
        QDragEnterEvent enter(to, actions, mime, Qt::LeftButton, modifiers);
        enter.ignore();
        QCoreApplication::sendEvent(target_widget, &enter);
        QDragMoveEvent move(to, actions, mime, Qt::LeftButton, modifiers);
        move.ignore();
        if (enter.isAccepted()) {
            move.setDropAction(enter.dropAction());
            QCoreApplication::sendEvent(target_widget, &move);
        }
        if (!enter.isAccepted() || !move.isAccepted()) {
            QDragLeaveEvent leave;
            QCoreApplication::sendEvent(target_widget, &leave);
            return;
        }
        QDropEvent drop(to, actions, mime, Qt::NoButton, modifiers);
        drop.setDropAction(move.dropAction());
        QCoreApplication::sendEvent(target_widget, &drop);
    });
    send_mouse(source, QEvent::MouseButtonPress, from, Qt::LeftButton, Qt::LeftButton, modifiers);
    send_mouse(source, QEvent::MouseMove, from + QPoint(24, 0), Qt::NoButton, Qt::LeftButton, modifiers);
    fileem::ui::drag::set_executor(nullptr);
    send_mouse(source, QEvent::MouseButtonRelease, from + QPoint(24, 0), Qt::LeftButton, Qt::NoButton, modifiers);
    wait_until([] { return false; }, std::chrono::milliseconds(50));
}

void Driver::click_header(fileem::columns::Column column) {
    click_at(table().horizontalHeader()->viewport(), table().header_point(column));
}

void Driver::click_crumb(const std::string& label) {
    // the last crumb with that name: scenarios name folders below <tmp>, whose own path may hold the same name
    // (D:\a\_temp on the Windows runners)
    const auto crumbs = tab().address()->crumb_buttons();
    for (auto it = crumbs.rbegin(); it != crumbs.rend(); ++it) {
        QToolButton* b = *it;
        if (b->text() == ui::plain_text(label)) {
            QTest::mouseClick(b, Qt::LeftButton);
            QCoreApplication::processEvents();
            return;
        }
    }
    throw std::runtime_error("no crumb \"" + label + "\"");
}

// ---- the tree ----

TreeNode* Driver::tree_node(const fs::path& p) {
    return tree().tree_model().find(p);
}

void Driver::expand_in_tree(const fs::path& dir) {
    // from the drive down: every folder on the way loads and opens, as a user clicking the arrows
    TreeNode* volume = nullptr;
    std::ptrdiff_t depth = -1;
    for (const auto& v : tree().tree_model().volumes_header()->children) {
        const std::ptrdiff_t d = std::distance(v->path.begin(), v->path.end());
        if (fs_util::is_same_or_inside(dir, v->path) && d > depth) {
            volume = v.get();
            depth = d;
        }
    }
    if (volume == nullptr) {
        wait_until([&] {
            for (const auto& v : tree().tree_model().volumes_header()->children) {
                if (fs_util::is_same_or_inside(dir, v->path)) {
                    volume = v.get();
                }
            }
            return volume != nullptr;
        });
    }
    if (volume == nullptr) {
        throw std::runtime_error("no drive in the tree holds " + dir.string());
    }
    TreeNode* node = volume;
    std::vector<fs::path> names;
    for (const fs::path& part : dir.lexically_relative(volume->path)) {
        if (!part.empty() && part != ".") {
            names.push_back(part);
        }
    }
    for (std::size_t i = 0; i <= names.size(); ++i) {
        tree().set_node_expanded(node, true);
        if (i == names.size()) {
            break;
        }
        const fs::path next = node->path / names[i];
        TreeNode* found = nullptr;
        const bool ok = wait_until([&] {
            for (const auto& c : node->children) {
                if (c->kind == TreeNode::Kind::Folder && c->path == next) {
                    found = c.get();
                }
            }
            return found != nullptr;
        });
        if (!ok) {
            throw std::runtime_error(next.string() + " didn't show up in the tree");
        }
        node = found;
    }
}

void Driver::right_click_in_tree(TreeNode* node) {
    FolderTree& t = tree();
    const QRect r = t.visualRect(t.tree_model().index_of(node));
    const QPoint pos(r.left() + 12, r.center().y());  // the row can be wider than the view
    QTest::mousePress(t.viewport(), Qt::RightButton, Qt::NoModifier, pos);
    QContextMenuEvent ev(QContextMenuEvent::Mouse, pos, t.viewport()->mapToGlobal(pos));
    QCoreApplication::sendEvent(t.viewport(), &ev);
    QTest::mouseRelease(t.viewport(), Qt::RightButton, Qt::NoModifier, pos);
    QCoreApplication::processEvents();
}

// ---- context menus ----

int Driver::row_of(const std::string& name) {
    ui::FileListModel& m = tab().list_model();
    for (int r = 0; r < m.rowCount(); ++r) {
        if (m.entry(r).name() == name) {
            return r;
        }
    }
    throw std::runtime_error("\"" + name + "\" is not in the list");
}

ui::FileGrid* Driver::grid() {
    return tab().grid();
}

QWidget* Driver::view_widget() {
    FileTab& t = tab();
    return t.view_mode() == fileem::view::Mode::Details || t.grid() == nullptr ? table().viewport()
                                                                         : static_cast<QWidget*>(t.grid());
}

QPoint Driver::row_point(const std::string& name) {
    const int r = row_of(name);
    FileTab& t = tab();
    if (t.view_mode() != fileem::view::Mode::Details && t.grid() != nullptr) {
        return t.grid()->center_of(r);
    }
    FileTable& tb = table();
    tb.scrollTo(tb.list_model().index(r, 0));
    const QRect rect = tb.visualRect(tb.list_model().index(r, 0));
    return QPoint(rect.left() + 40, rect.center().y());
}

void Driver::click_item(const std::string& name, Qt::KeyboardModifiers modifiers, bool dbl) {
    const QPoint pos = row_point(name);
    QWidget* w = view_widget();
    if (dbl) {
        // press and release, then the double-click event, then the release of that second click: what a hand does
        QTest::mouseClick(w, Qt::LeftButton, modifiers, pos);
        QTest::mouseDClick(w, Qt::LeftButton, modifiers, pos);
        QTest::mouseRelease(w, Qt::LeftButton, modifiers, pos);
    } else {
        QTest::mouseClick(w, Qt::LeftButton, modifiers, pos);
    }
    QCoreApplication::processEvents();
}

void Driver::wheel(int delta, Qt::KeyboardModifiers modifiers) {
    QWidget* w = view_widget();
    const QPoint pos = w->rect().center();
    QWheelEvent e(QPointF(pos), QPointF(w->mapToGlobal(pos)), QPoint(), QPoint(0, delta), Qt::NoButton, modifiers,
                  Qt::NoScrollPhase, false);
    QCoreApplication::sendEvent(w, &e);
    QCoreApplication::processEvents();
}

namespace {
void right_click_at(QWidget* w, const QPoint& pos) {
    QTest::mousePress(w, Qt::RightButton, Qt::NoModifier, pos);
    QContextMenuEvent ev(QContextMenuEvent::Mouse, pos, w->mapToGlobal(pos));
    QCoreApplication::sendEvent(w, &ev);
    QTest::mouseRelease(w, Qt::RightButton, Qt::NoModifier, pos);
    QCoreApplication::processEvents();
}
}  // namespace

void Driver::right_click_row(const std::string& name) {
    const QPoint pos = row_point(name);
    right_click_at(view_widget(), pos);
}

void Driver::right_click_empty() {
    QWidget* w = view_widget();
    right_click_at(w, QPoint(w->width() / 2, w->height() - 3));
}

QMenu* Driver::open_menu() {
    for (QMenu* m : {tab().context_menu(), tree().context_menu()}) {
        if (m != nullptr && m->isVisible()) {
            return m;
        }
    }
    return nullptr;
}

// ---- the list ----

std::vector<std::string> Driver::list_names() {
    return tab().shown_names();
}

std::vector<std::string> Driver::selected_names() {
    std::vector<std::string> out;
    for (const FileEntry& e : tab().selected_entries()) {
        out.push_back(e.name());
    }
    return out;
}

void Driver::select_names(const std::vector<std::string>& names) {
    std::vector<fs::path> paths;
    for (const std::string& n : names) {
        const int row = [&] {
            for (int r = 0; r < tab().list_model().rowCount(); ++r) {
                if (tab().list_model().entry(r).name() == n) {
                    return r;
                }
            }
            return -1;
        }();
        if (row < 0) {
            throw std::runtime_error("\"" + n + "\" is not in the list");
        }
        paths.push_back(tab().list_model().entry(row).path());
    }
    table().restore_selection(paths, true);
    tab().view()->setFocus();
    tab().ensure_visible(table().focused_row());
}

// ---- fakes ----

std::shared_ptr<ListingGate> Driver::hold_listing(const fs::path& dir) {
    auto gate = std::make_shared<ListingGate>();
    gate->dir = dir;
    gates_.push_back(gate);
    // every gate sees every listing; the hook is replaced with one that asks all of them
    std::vector<std::shared_ptr<ListingGate>> all = gates_;
    FileTab::set_after_listing([all](const fs::path& listed, std::stop_token stop) {
        for (const auto& g : all) {
            std::unique_lock lock(g->mutex);
            if (!g->armed || listed != g->dir) {
                continue;
            }
            g->reached = true;
            g->cv.notify_all();
            g->cv.wait(lock, stop, [&] { return g->released; });
            if (stop.stop_requested() && !g->released) {
                g->cancelled = true;
            }
            g->armed = false;  // later listings of the folder pass
        }
    });
    return gate;
}

void Driver::count_selection_changes() {
    selection_changes_ = 0;
    QObject::connect(table().selectionModel(), &QItemSelectionModel::selectionChanged, window_.get(),
                     [this] { ++selection_changes_; });
}

}  // namespace fileem::bdd
