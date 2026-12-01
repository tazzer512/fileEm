#pragma once
// The theme in the running app (Java's Theme.apply / style): one theme for the whole process, set as the application's
// style sheet and palette, so every open window and every dialog opened later follow it at once. A window's own style
// sheet is never touched. The sheets are resources (`:/themes/...`, from src/ui/themes); core/theme does the text work.

#include <QIcon>
#include <QPalette>
#include <QString>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "core/theme.h"

namespace fileem::ui::themes {

/// The current family and mode (Classic light until something is applied).
theme::Family family();
bool dark();

/// Sets the theme; re-applying the current one does nothing (it would restyle every window).
void apply(theme::Family family, bool dark);
/// Keeps the mode, switches the family.
void apply(theme::Family family);
/// Keeps the family, switches the mode.
void apply(bool dark);
void toggle();

/// The current theme's colour tokens (`token: colour` of its .colors sheet; Classic dark: Primer Dark's, Classic
/// light: none), read once per theme change.
const std::map<std::string, std::string>& current_colors();
/// Goes up on every theme change (caches of colours made from the theme compare it).
int generation();

/// A theme resource's text (`:/themes/<name>`), empty when there is none.
QString resource(const std::string& name);
/// fileEm's own sheet, under every theme.
QString app_sheet();
/// A family's colour tokens in one mode (none for Classic).
std::map<std::string, std::string> colors(theme::Family family, bool dark);
/// The application style sheet for a theme: the app sheet, then the family's shape sheet with its colours filled in.
/// `missing` gets the tokens the colour sheet lacks.
QString style_sheet(theme::Family family, bool dark, std::set<std::string>* missing = nullptr);
/// The sheets the current theme added (core/theme::sheets of the current family and mode).
std::vector<std::string> applied_sheets();

/// The palette of a theme: the system's for Classic light, the theme's colours otherwise, so what the style sheet
/// doesn't reach (delegates, icons drawn in the text colour) matches.
QPalette palette(theme::Family family, bool dark);

/// The app icon in all its sizes (16 to 512 px), loaded once.
/// Makes app_icon() the application's icon (dialogs and windows without their own take it), except on macOS:
/// there Qt would also replace the Dock icon with one drawn from these PNGs at a fixed size, blurry next to the
/// bundle's fileem.icns. Windows set their icon themselves, so they have it on every system.
void set_application_icon();
const QIcon& app_icon();
/// How often app_icon() read the files (tests: once).
int app_icon_loads();

}  // namespace fileem::ui::themes
