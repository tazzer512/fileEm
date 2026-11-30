#pragma once
// Watches folders for changes (port of fs/DirWatcher). Listeners run on the UI thread through the
// dispatcher, debounced per folder: a burst of changes is one call. Folders are keyed by real path
// (a folder opened through a link and directly shares one OS watch). Reads (opening a folder or a
// file in it) are never changes, or every listing and thumbnail read would refresh the folder
// again, endlessly. When the OS says it dropped events, every watched folder counts as changed.

#include <atomic>
#include <chrono>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <system_error>
#include <vector>

#include "core/dispatcher.h"
#include "core/jobs.h"

namespace fileem::platform {

class DirWatcher;
class WatchRegistrar;

/// Runs `attempt` again while it fails with "access denied", for up to a second, on Windows: an antivirus scanner or
/// the indexer may hold a folder for a moment. The last result; elsewhere `attempt` runs once.
std::error_code retry_while_busy(const std::function<std::error_code()>& attempt);

/// Stops its listener when closed or destroyed. After close() returns the listener is never called
/// again, not even for a change already queued.
class WatchHandle {
public:
    WatchHandle() = default;
    WatchHandle(WatchHandle&& other) noexcept;
    WatchHandle& operator=(WatchHandle&& other) noexcept;
    WatchHandle(const WatchHandle&) = delete;
    WatchHandle& operator=(const WatchHandle&) = delete;
    ~WatchHandle() { close(); }

    void close();
    /// False for a handle that watches nothing (the folder could not be watched).
    bool active() const { return static_cast<bool>(state_); }

private:
    friend class DirWatcher;
class WatchRegistrar;
    struct State;
    explicit WatchHandle(std::shared_ptr<State> state) : state_(std::move(state)) {}
    std::shared_ptr<State> state_;
};

class DirWatcher {
public:
    static constexpr std::chrono::milliseconds kDebounce{400};

    /// Destroy it on the UI thread before `jobs` and `dispatcher`; handles may outlive it.
    DirWatcher(Jobs& jobs, Dispatcher& dispatcher, std::chrono::milliseconds debounce = kDebounce);
    ~DirWatcher();
    DirWatcher(const DirWatcher&) = delete;
    DirWatcher& operator=(const DirWatcher&) = delete;

    /// Calls `on_change` (on the UI thread) whenever the content of `dir` changes. Registering
    /// touches the file system (it can block on a hung mount): call it off the UI thread. A folder
    /// that cannot be watched gives an inactive handle.
    WatchHandle watch(const std::filesystem::path& dir, std::function<void()> on_change);
    /// watch() for jobs: the registrar stays safe to call after this watcher is destroyed (jobs end after it).
    WatchRegistrar registrar() const;

    /// Tests: called on the registering thread around the file-system calls of a registration, with "identity"
    /// (before stat), "add" (before the OS watch is added) and "added" (after it, before it is recorded). nullptr
    /// removes it.
    static void set_registration_hook(std::function<void(const std::filesystem::path&, const std::string&)> hook);

    /// What the OS does when its event queue overflows (inotify's IN_Q_OVERFLOW): every watched folder
    /// is reported as changed. Public so tests can trigger it.
    void report_dropped_events();

    /// Folders with an OS watch right now (tests).
    std::size_t watched_folders() const;
    /// The folders with an open OS watch (tests, diagnostics).
    std::vector<std::filesystem::path> watched_dirs() const;
    /// The last 200 things done to the OS watches, oldest first (diagnostics), and adding one of the caller's.
    std::vector<std::string> events() const;
    void note(const std::string& what);

    /// Whether watches have to be released before their folders change (Windows).
#ifdef _WIN32
    static constexpr bool kReleaseToChange = true;
#else
    static constexpr bool kReleaseToChange = false;
#endif

    /// Windows can't rename, move or delete a folder while it or a folder in it is watched: the watch holds it open
    /// ("Access denied"). Closes the OS watches on `path` and below until the returned token is dropped, which watches
    /// the folders still wanted that exist again and reports them changed (a tab or tree inside a renamed folder moves
    /// to the new path and watches that). Touches the file system. Elsewhere it does nothing (nullptr).
    [[nodiscard]] std::shared_ptr<void> release_under(const std::filesystem::path& path);
    /// release_under for any thread (a file operation's): does nothing once the watcher is gone.
    std::function<std::shared_ptr<void>(const std::filesystem::path&)> releaser() const;

    struct Impl;  // opaque

private:
    friend class WatchRegistrar;
    static WatchHandle register_watch(const std::shared_ptr<Impl>& impl, const std::filesystem::path& dir,
                                      std::function<void()> on_change);
    static std::shared_ptr<void> release_under(const std::shared_ptr<Impl>& impl, const std::filesystem::path& path);
    std::shared_ptr<Impl> impl_;
};

/// A way to register watches that may outlive the DirWatcher (a job's work function keeps one, never the watcher):
/// once the watcher is destroyed it registers nothing and gives inactive handles. Copies share it; any thread.
class WatchRegistrar {
public:
    WatchRegistrar() = default;
    /// DirWatcher::watch while the watcher exists; an inactive handle after.
    WatchHandle watch(const std::filesystem::path& dir, std::function<void()> on_change) const;
    /// Whether the watcher still exists.
    bool alive() const;

private:
    friend class DirWatcher;
    explicit WatchRegistrar(std::weak_ptr<DirWatcher::Impl> impl) : impl_(std::move(impl)) {}
    std::weak_ptr<DirWatcher::Impl> impl_;
};

}  // namespace fileem::platform
