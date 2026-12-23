// MainWindow's toolbar with its menus (views, tools, themes), and About.
#include "ui/main_window.h"

#include <QActionGroup>
#include <QDialog>
#include <QLabel>
#include <QSysInfo>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

#include "core/app_info.h"
#include "core/file_types.h"
#include "core/fs_util.h"
#include "core/os.h"
#include "core/theme.h"
#include "platform/clipboard.h"
#include "ui/context_menu.h"
#include "ui/dialogs.h"
#include "ui/dnd.h"
#include "ui/mac_keys.h"
#include "ui/main_window_helpers.h"
#include "ui/mdi.h"
#include "ui/preview_window.h"
#include "ui/qt_text.h"
#include "ui/themes.h"

namespace fileem::ui {

namespace fs = std::filesystem;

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

}  // namespace

void MainWindow::build_toolbar() {
    toolbar_ = addToolBar(QStringLiteral("Navigation"));
    toolbar_->setObjectName(QStringLiteral("toolbar"));
    toolbar_->setMovable(false);
    toolbar_->setFloatable(false);
    toolbar_->setToolButtonStyle(Qt::ToolButtonIconOnly);
    toolbar_->setIconSize(QSize(mdi::kToolbarSize, mdi::kToolbarSize));
    // back, forward, up, refresh | new folder, cut, copy, paste, rename, delete, properties |
    // new tab, bookmark, then on the right view, preview, hidden, dual, tools, palette, about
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
    connect(theme_menu_, &QMenu::aboutToShow, this, [this] { sync_theme_menu(); });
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

}  // namespace fileem::ui
