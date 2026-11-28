#pragma once
// What the windows share: the dispatcher onto the GUI thread, the background jobs, the folder
// watcher, the session and the OS shell. One per main window; the destruction order is the
// reverse of the declaration (jobs end before the dispatcher goes).

#include <filesystem>
#include <functional>
#include <memory>
#include <vector>

#include "core/jobs.h"
#include "core/session.h"
#include "ops/trash.h"
#include "platform/dir_watcher.h"
#include "platform/file_clipboard.h"
#include "platform/shell.h"
#include "ui/qt_dispatcher.h"
#include "ui/thumbnails.h"

namespace fileem::ui {

struct Services {
    explicit Services(std::unique_ptr<Session> s) : session(std::move(s)) {}

    QtDispatcher dispatcher;
    /// The decoder threads and the cache of the image thumbnails the icon views show.
    Thumbnails thumbnails{dispatcher};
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
    /// Whether a folder is on a drive being ejected (set by the window; the trees stop watching there).
    std::function<bool(const std::filesystem::path&)> on_ejecting_drive;
    /// Files dropped into a folder (set by the window, which asks Move or Copy once the drag ended).
    std::function<void(const std::vector<std::filesystem::path>&, const std::filesystem::path&)> drop;
};

}  // namespace fileem::ui
