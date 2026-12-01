#pragma once
// The Mac keyboard. Qt gives Cmd as ControlModifier and the physical Ctrl key as MetaModifier there, so every shortcut
// is Cmd, like Java's isShortcutDown. Two kinds of key need more:
// - Finder's: Cmd+Down opens, Cmd+Up goes up, Cmd+Backspace deletes (Java's MainWindow.onKey), which take Cmd+arrows;
// - Explorer's Ctrl keys in the list and the grid (Ctrl+arrows move the focus without selecting, Ctrl+Space marks):
//   on a Mac they are on the physical Ctrl key.
#include <optional>

#include <Qt>

class QKeyEvent;

namespace fileem::ui::mac_keys {

/// Whether the Mac keys apply: on macOS, or as tests set it (nullopt: back to the OS).
bool on();
void set_for_tests(std::optional<bool> enabled);

/// The physical Ctrl key with an arrow, page, Home/End or Space key on a Mac: Explorer's Ctrl key.
bool is_explorer_ctrl(const QKeyEvent& event);
/// `mods` with the physical Ctrl key (Meta) read as Qt's Control, for is_explorer_ctrl events.
Qt::KeyboardModifiers as_explorer(Qt::KeyboardModifiers mods);

}  // namespace fileem::ui::mac_keys
