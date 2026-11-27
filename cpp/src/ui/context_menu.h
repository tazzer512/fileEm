#pragma once
// Renders a menu model (ui/menu_model) into a QMenu. Menus are built per request, filled before they
// are shown: the item ids go to `run`, which maps them to commands.

#include <QMenu>
#include <functional>
#include <string>

#include "ui/menu_model.h"

namespace fileem::ui {

/// A new menu (deleted when it closes) over `items`. Labels show literally, hints stand at the right.
/// `run` is called with the id of the item the user picks.
QMenu* render_menu(QWidget* parent, const menu::Items& items, std::function<void(const std::string&)> run);

/// Fills an existing menu (the view and sort buttons' own, rebuilt at every opening) with the items.
void fill_menu(QMenu* menu, const menu::Items& items, const std::function<void(const std::string&)>& run);

/// The text of an action as the model names it: no mnemonic doubling, no shortcut hint.
std::string action_label(const QAction* action);

/// The action at a label path ("Sort by > Size", ellipses ignored) of a rendered menu, or null.
QAction* find_action(QMenu* menu, const std::string& label_path);

}  // namespace fileem::ui
