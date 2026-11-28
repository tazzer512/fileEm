#pragma once
// What the process tells Qt about itself before any window shows (main.cpp calls it right after the QApplication is
// made): the name and version, and the desktop file name, which Wayland uses as the app id and X11 as the window class,
// so the launcher entry (packaging/linux/com.fileem.FileEm.desktop) and its icon belong to the running windows.

namespace fileem::ui {

void setup_application();

}  // namespace fileem::ui
