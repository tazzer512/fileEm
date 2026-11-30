#include "ui/context_menu.h"

#include <QAction>
#include <QFont>

#include "ui/mdi.h"
#include "ui/qt_text.h"

namespace fileem::ui {

namespace {

void fill(QMenu* menu, const menu::Items& items, const std::function<void(const std::string&)>& run) {
    for (const menu::Item& item : items) {
        if (item.separator) {
            menu->addSeparator();
            continue;
        }
        QString text = plain_text(item.label);
        if (!item.hint.empty()) {
            text += QLatin1Char('\t') + qstr(item.hint);
        }
        if (item.is_submenu()) {
            QMenu* sub = menu->addMenu(mdi::icon_named(item.icon), text);
            sub->menuAction()->setEnabled(item.enabled);
            fill(sub, item.children, run);
            continue;
        }
        QAction* a = menu->addAction(mdi::icon_named(item.icon), text);
        if (!item.icon.empty()) {
            a->setProperty("icon-id", qstr(item.icon));
        }
        a->setEnabled(item.enabled);
        if (item.checkable) {
            a->setCheckable(true);
            a->setChecked(item.checked);
        }
        if (item.is_default) {
            QFont f = a->font();
            f.setBold(true);
            a->setFont(f);
        }
        const std::string id = item.id;
        QObject::connect(a, &QAction::triggered, menu, [run, id] { run(id); });
    }
}

}  // namespace

QMenu* render_menu(QWidget* parent, const menu::Items& items, std::function<void(const std::string&)> run) {
    auto* menu = new QMenu(parent);
    menu->setObjectName(QStringLiteral("context-menu"));
    menu->setAttribute(Qt::WA_DeleteOnClose);
    fill(menu, items, run);
    return menu;
}

void fill_menu(QMenu* menu, const menu::Items& items, const std::function<void(const std::string&)>& run) {
    fill(menu, items, run);
}

std::string action_label(const QAction* action) {
    QString text = action->text();
    if (const int tab = text.indexOf(QLatin1Char('\t')); tab >= 0) {
        text.truncate(tab);
    }
    text.replace(QStringLiteral("&&"), QStringLiteral("&"));
    return utf8(text);
}

QAction* find_action(QMenu* menu, const std::string& label_path) {
    const auto gt = label_path.find(" > ");
    const std::string head = menu::plain(label_path.substr(0, gt));
    for (QAction* a : menu->actions()) {
        if (a->isSeparator() || menu::plain(action_label(a)) != head) {
            continue;
        }
        if (gt == std::string::npos) {
            return a;
        }
        return a->menu() != nullptr ? find_action(a->menu(), label_path.substr(gt + 3)) : nullptr;
    }
    return nullptr;
}

}  // namespace fileem::ui
