#pragma once
// Small helpers the main window's source files share.
#include <QAction>
#include <QToolBar>
#include <QWidget>
#include <filesystem>
#include <string>
#include <vector>

#include "core/fs_util.h"
#include "ui/explorer_side.h"
#include "ui/mdi.h"

namespace fileem::ui {

/// The side a widget belongs to, or null.
inline ExplorerSide* side_of(QWidget* w) {
    for (; w != nullptr; w = w->parentWidget()) {
        if (auto* s = qobject_cast<ExplorerSide*>(w)) {
            return s;
        }
    }
    return nullptr;
}

/// "name" or "3 items", for questions.
inline std::string describe(const std::vector<std::filesystem::path>& paths) {
    return paths.size() == 1 ? "\"" + fs_util::display_name(paths[0]) + "\"" : std::to_string(paths.size()) + " items";
}

/// Marks a toolbar button with the icon name it shows (tests tell the icons apart by it).
inline void mark_icon(QToolBar* bar, QAction* a, mdi::Name name) {
    a->setProperty("icon-id", mdi::id(name));
    if (QWidget* w = bar->widgetForAction(a)) {
        w->setProperty("icon-id", mdi::id(name));
    }
}

}  // namespace fileem::ui
