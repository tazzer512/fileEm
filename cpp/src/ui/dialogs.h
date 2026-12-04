#pragma once
// The app's dialogs (port of ui/Dialogs). They never block: each one opens window-modal over its
// owner with `QDialog::open()` and reports through a callback, so no nested event loop runs inside
// a key handler or an operation flow (and tests can answer them: every dialog is a QDialog named
// "dialog", its buttons are named "dialog-ok" / "dialog-cancel", the name field "dialog-editor",
// the validation message "dialog-error").

#include <QDialog>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <vector>

class QWidget;

namespace fileem::ui::dialogs {

/// An error message for a name, or nullopt when it is fine (checked after validate_name).
using NameValidator = std::function<std::optional<std::string>(const std::string&)>;

/// Asks for a file name. Only the base name (up to the last dot) is preselected, so typing keeps the
/// extension. OK is refused while the name is invalid (`fs_util::validate_name`) or `validator`
/// objects: the message shows in the dialog and it stays open. `on_accept` gets the trimmed name.
QDialog* ask_name(QWidget* owner, const std::string& title, const std::string& prompt, const std::string& initial,
                  NameValidator validator, std::function<void(const std::string&)> on_accept);

/// Reports the outcome of a background check: a message keeps the name dialog open showing it, nullopt closes it.
/// Safe to call after the dialog is gone.
using NameDone = std::function<void(std::optional<std::string>)>;

/// ask_name whose check (and the change it leads to) runs in the background, off the UI thread: on OK, after
/// `fs_util::validate_name`, the field and OK are disabled and `on_accept(name, done)` is called; `done` reports the
/// outcome (see NameDone). Cancel still closes the dialog meanwhile.
QDialog* ask_name_async(QWidget* owner, const std::string& title, const std::string& prompt,
                        const std::string& initial, std::function<void(const std::string&, NameDone)> on_accept);

/// The Commander-style "copy to" prompt: a message and an editable target folder (all of it selected).
/// `on_accept` gets the trimmed text; a blank one closes the dialog and does nothing.
QDialog* ask_target(QWidget* owner, const std::string& title, const std::string& message, const std::string& initial,
                    std::function<void(const std::string&)> on_accept);

/// Asks for a line of text (all of `initial` selected); `on_accept` gets it trimmed, also when blank.
QDialog* ask_text(QWidget* owner, const std::string& title, const std::string& prompt, const std::string& initial,
                  std::function<void(const std::string&)> on_accept);

/// Asks for a command to run (C++ only, "Run command…"): `message` above an editable list of `history` (newest first;
/// the field starts empty, named "dialog-editor" like the other dialogs' fields, the list "dialog-command") and a
/// "Run in terminal" box ("dialog-terminal") set to `in_terminal`. Run ("dialog-ok") calls `on_accept` with the trimmed
/// command and the box; a blank command only closes the dialog.
QDialog* ask_command(QWidget* owner, const std::string& message, const std::vector<std::string>& history,
                     bool in_terminal, std::function<void(const std::string&, bool)> on_accept);

/// A question with `accept_text` and Cancel; `on_accept` runs only for the first.
QDialog* confirm(QWidget* owner, const std::string& title, const std::string& message, const std::string& accept_text,
                 std::function<void()> on_accept);

/// What a drop should do: Move (the default button), Copy, or nothing (Cancel). `what` names the dropped
/// items; `on_choice` gets true for Move, false for Copy, and is not called for Cancel.
QDialog* move_or_copy(QWidget* owner, const std::string& what, const std::filesystem::path& target,
                      std::function<void(bool move)> on_choice);

/// A message with OK.
QDialog* info(QWidget* owner, const std::string& title, const std::string& message);

/// A message with OK.
QDialog* error(QWidget* owner, const std::string& title, const std::string& message);

/// A header and a read-only list of lines (the items an operation could not process).
QDialog* error_list(QWidget* owner, const std::string& title, const std::string& header,
                    const std::vector<std::string>& lines);

}  // namespace fileem::ui::dialogs
