#pragma once
// The OS side of the watcher: one watch per real folder path, events reported to a sink. Linux:
// inotify (dir_watcher_linux.cpp). Windows: ReadDirectoryChangesW (dir_watcher_win.cpp). macOS: FSEvents
// (dir_watcher_mac.cpp).
#include <filesystem>
#include <memory>
#include <optional>
#include <string>

#include "core/jobs.h"

namespace fileem::platform {

/// Called from the backend's thread.
class WatchSink {
public:
    virtual ~WatchSink() = default;
    /// Something in (or about) the folder behind watch `id` changed.
    virtual void changed(int id) = 0;
    /// The watch `id` is gone (the folder was deleted or its volume went away).
    virtual void gone(int id) = 0;
    /// The OS dropped events: any folder may have changed.
    virtual void dropped() = 0;
    /// A line for the diagnostics log (DirWatcher::events).
    virtual void note(const std::string& what) = 0;
};

class WatchBackend {
public:
    virtual ~WatchBackend() = default;
    /// Starts watching the folder (a real path); the id of its watch, nullopt when it cannot be
    /// watched. The same folder (or another path to it) gives the same id while it is watched.
    virtual std::optional<int> add(const std::filesystem::path& real_dir) = 0;
    virtual void remove(int id) = 0;
    /// Tells a folder from another folder created at the same path later (device and inode):
    /// empty when the OS does not need it.
    virtual std::string identity(const std::filesystem::path& real_dir) = 0;
    /// Stops the thread(s); called before the sink goes away.
    virtual void stop() = 0;
};

/// FSEvents (macOS) reports a whole tree: whether an event at `event_path` is about the watched folder
/// `dir` itself or one of its direct children. Both are real paths; a trailing '/' is ignored.
bool fsevent_concerns(const std::string& dir, const std::string& event_path);
/// Whether `event_path` is the watched folder `dir` itself.
bool fsevent_is_folder(const std::string& dir, const std::string& event_path);

/// Starts the OS watch machinery on a job of `jobs`; nullptr when the OS offers none.
std::unique_ptr<WatchBackend> make_watch_backend(Jobs& jobs, WatchSink& sink, JobHandle& job);

}  // namespace fileem::platform
