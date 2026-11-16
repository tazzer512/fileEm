#pragma once
// What the windows share: the dispatcher onto the GUI thread, the background jobs, the folder
// watcher, the session and the OS shell. One per main window; the destruction order is the
// reverse of the declaration (jobs end before the dispatcher goes).

#include <memory>

#include "core/jobs.h"
#include "core/session.h"
#include "ops/trash.h"
#include "platform/dir_watcher.h"
#include "platform/file_clipboard.h"
#include "platform/shell.h"
#include "ui/qt_dispatcher.h"

namespace fileem::ui {

struct Services {
    explicit Services(std::unique_ptr<Session> s) : session(std::move(s)) {}

    QtDispatcher dispatcher;
    Jobs jobs{dispatcher};
    platform::DirWatcher watcher{jobs, dispatcher};
    std::unique_ptr<Session> session;
    platform::Shell shell{jobs};
    /// Where Trash operations go (tests install a fake: nothing ever reaches the real Trash).
    std::shared_ptr<ops::trash::Backend> trash = ops::trash::system_backend();
    /// The OS clipboard (QClipboard); the file clipboard works on it.
    std::unique_ptr<platform::ClipboardBackend> clipboard_backend = platform::make_qt_clipboard();
    platform::FileClipboard clipboard{*clipboard_backend};
    /// False in tests that must not see changes made behind the app's back ("watching is switched off").
    bool watching = true;
};

}  // namespace fileem::ui
