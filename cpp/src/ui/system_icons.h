#pragma once
// Icons from the system's icon themes (freedesktop layout: <search path>/<theme>/index.theme and its Directories). The
// macOS theme's toolbar (ui/mdi toolbar_icon) draws its symbolic icons from here. Unlike QIcon::fromTheme this looks in
// a named theme (WhiteSur) without making it the application's icon theme, and gives the file, which the toolbar
// recolours. Only local icon folders are read (QIcon::themeSearchPaths: ~/.local/share/icons, /usr/share/icons ...),
// as QIcon::fromTheme does; results are cached.

#include <QString>
#include <QStringList>

namespace fileem::ui::system_icons {

/// The file of icon `name` (e.g. "go-previous-symbolic", an SVG or PNG) in the first of `themes` that has it, searched in
/// QIcon::themeSearchPaths(); empty when none has it.
QString find(const QString& name, const QStringList& themes);

/// The themes the macOS theme's toolbar looks in: WhiteSur, then the system's own icon theme.
QStringList mac_themes();

/// Forgets what was found (tests change the search paths).
void clear_cache();

}  // namespace fileem::ui::system_icons
