#pragma once
// What the process tells Qt about itself before any window shows (main.cpp calls it right after the QApplication is
// made): the name and version, and the desktop file name, which Wayland uses as the app id and X11 as the window class,
// so the launcher entry (packaging/linux/com.fileem.FileEm.desktop) and its icon belong to the running windows; and on
// Wayland the title bar fileEm draws itself.

namespace fileem::ui {

void setup_application();

/// Whether fileEm's own Wayland title bar (ui/wayland_decoration: macOS's under the macOS theme, Qt's Adwaita one
/// otherwise) is built in: Linux, with Qt's WaylandClient.
bool own_title_bar_built();
/// Makes Qt Wayland give the windows that title bar (QT_WAYLAND_DECORATION=fileem), unless the variable is set
/// already; nothing without it built in. setup_application calls it. Programs fileEm starts inherit the variable;
/// other Qt apps don't know the name and use their default title bar.
void use_own_title_bar();

}  // namespace fileem::ui
