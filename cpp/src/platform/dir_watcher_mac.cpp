// macOS backend: one FSEvents stream per watched folder, with file-level events, delivered on a serial
// dispatch queue. FSEvents watches a whole tree, so only events about the folder itself or a direct
// child count (fsevent_concerns). Streams are stopped and released on the queue, never on the
// caller's thread: a callback in progress may wait for the watcher's lock, which the caller may hold.
#include <CoreServices/CoreServices.h>
#include <dispatch/dispatch.h>
#include <sys/stat.h>
#include <time.h>

#include <atomic>
#include <cstdio>
#include <map>
#include <mutex>
#include <set>
#include <string>

#include "core/fs_util.h"
#include "platform/dir_watcher_backend.h"

namespace fileem::platform {

namespace {

class FsEventsBackend;

/// The stream's context: which backend and which watch (freed by FSEvents through `release`).
struct StreamInfo {
    FsEventsBackend* backend;
    int id;
    std::string dir;
    timespec started;  // wall clock when the stream was made (events from before it are stale)
};

bool before(const timespec& a, const timespec& b) {
    return a.tv_sec < b.tv_sec || (a.tv_sec == b.tv_sec && a.tv_nsec < b.tv_nsec);
}

class FsEventsBackend final : public WatchBackend {
public:
    explicit FsEventsBackend(WatchSink& sink) : sink_(sink) {
        queue_ = dispatch_queue_create("fileem.dirwatcher", DISPATCH_QUEUE_SERIAL);
    }

    ~FsEventsBackend() override {
        stop();
        if (queue_ != nullptr) {
            dispatch_release(queue_);
        }
    }

    bool ok() const { return queue_ != nullptr; }

    std::optional<int> add(const std::filesystem::path& dir) override {
        struct stat st {};
        if (::stat(dir.c_str(), &st) != 0 || !S_ISDIR(st.st_mode)) {
            return std::nullopt;  // FSEvents takes any path; folders only, like inotify's IN_ONLYDIR
        }
        const std::string path = fs_util::to_utf8(dir);
        {
            const std::lock_guard lock(mutex_);
            if (stopped_) {
                return std::nullopt;
            }
            const auto it = ids_.find(path);
            if (it != ids_.end()) {
                return it->second;  // the same folder gives the same id while it is watched
            }
        }
        const int id = next_id_++;
        timespec now {};
        ::clock_gettime(CLOCK_REALTIME, &now);
        auto* info = new StreamInfo{this, id, path, now};
        FSEventStreamContext context{};
        context.info = info;
        context.release = [](const void* p) { delete static_cast<const StreamInfo*>(p); };
        CFStringRef cf_path = CFStringCreateWithCString(nullptr, path.c_str(), kCFStringEncodingUTF8);
        if (cf_path == nullptr) {
            delete info;
            return std::nullopt;
        }
        CFArrayRef paths = CFArrayCreate(nullptr, reinterpret_cast<const void**>(&cf_path), 1, &kCFTypeArrayCallBacks);
        CFRelease(cf_path);
        FSEventStreamRef stream = FSEventStreamCreate(
            nullptr, &FsEventsBackend::callback, &context, paths, kFSEventStreamEventIdSinceNow, 0.05,
            kFSEventStreamCreateFlagFileEvents | kFSEventStreamCreateFlagNoDefer | kFSEventStreamCreateFlagWatchRoot);
        CFRelease(paths);
        if (stream == nullptr) {
            delete info;  // never retained: FSEvents won't call release
            return std::nullopt;
        }
        {
            const std::lock_guard lock(mutex_);  // live before it starts: its first events are delivered
            streams_[id] = stream;
            ids_[path] = id;
            live_.insert(id);
        }
        FSEventStreamSetDispatchQueue(stream, queue_);
        if (!FSEventStreamStart(stream)) {
            if (FSEventStreamRef taken = take(id)) {
                FSEventStreamInvalidate(taken);
                FSEventStreamRelease(taken);
            }
            return std::nullopt;
        }
        return id;
    }

    void remove(int id) override {
        if (FSEventStreamRef stream = take(id)) {
            dispatch_async_f(queue_, stream, &FsEventsBackend::finish);
        }
    }

    std::string identity(const std::filesystem::path& dir) override {
        struct stat st {};
        if (::stat(dir.c_str(), &st) != 0) {
            return {};
        }
        return std::to_string(static_cast<unsigned long long>(st.st_dev)) + ":" +
               std::to_string(static_cast<unsigned long long>(st.st_ino));
    }

    void stop() override {
        std::map<int, FSEventStreamRef> streams;
        {
            const std::lock_guard lock(mutex_);
            if (stopped_) {
                return;
            }
            stopped_ = true;
            streams.swap(streams_);
            live_.clear();
            ids_.clear();
        }
        for (auto& [id, stream] : streams) {
            dispatch_async_f(queue_, stream, &FsEventsBackend::finish);
        }
        // waits for callbacks in progress and the streams' release: the sink may go away after this
        dispatch_sync_f(queue_, nullptr, [](void*) {});
    }

private:
    /// Forgets watch `id` (no more deliveries, its path may be watched anew); its stream, or nullptr.
    FSEventStreamRef take(int id) {
        const std::lock_guard lock(mutex_);
        live_.erase(id);
        for (auto p = ids_.begin(); p != ids_.end(); ++p) {
            if (p->second == id) {
                ids_.erase(p);
                break;
            }
        }
        const auto it = streams_.find(id);
        if (it == streams_.end()) {
            return nullptr;
        }
        FSEventStreamRef stream = it->second;
        streams_.erase(it);
        return stream;
    }

    static void finish(void* p) {
        auto* stream = static_cast<FSEventStreamRef>(p);
        FSEventStreamStop(stream);
        FSEventStreamInvalidate(stream);
        FSEventStreamRelease(stream);
    }

    static void callback(ConstFSEventStreamRef, void* info, size_t count, void* event_paths,
                         const FSEventStreamEventFlags flags[], const FSEventStreamEventId[]) {
        const auto* s = static_cast<const StreamInfo*>(info);
        s->backend->deliver(*s, count, static_cast<char**>(event_paths), flags);
    }

    void deliver(const StreamInfo& s, size_t count, char** paths, const FSEventStreamEventFlags flags[]) {
        {
            const std::lock_guard lock(mutex_);
            if (live_.count(s.id) == 0) {
                return;  // removed while this was queued
            }
        }
        bool changed = false;
        for (size_t i = 0; i < count; ++i) {
            const FSEventStreamEventFlags f = flags[i];
            if ((f & (kFSEventStreamEventFlagMustScanSubDirs | kFSEventStreamEventFlagUserDropped |
                      kFSEventStreamEventFlagKernelDropped)) != 0) {
                sink_.dropped();  // events were lost: anything may have changed
                continue;
            }
            const std::string path = paths[i];
            char hex[16];
            std::snprintf(hex, sizeof hex, "%x", static_cast<unsigned>(f));
            sink_.note("fsevent " + std::to_string(s.id) + " " + hex + " " + path);
            if ((f & kFSEventStreamEventFlagRootChanged) != 0 ||
                ((f & kFSEventStreamEventFlagItemRemoved) != 0 && fsevent_is_folder(s.dir, path) &&
                 identity(s.dir).empty())) {
                if (FSEventStreamRef stream = take(s.id)) {
                    dispatch_async_f(queue_, stream, &FsEventsBackend::finish);  // after this callback returns
                }
                sink_.gone(s.id);
                return;
            }
            if (fsevent_concerns(s.dir, path) && !stale(s, path)) {
                changed = true;
            }
        }
        if (changed) {
            sink_.changed(s.id);
        }
    }

    /// FSEvents also delivers changes made just before the stream started (the folder's own creation, a file
    /// written right before). Every change after the start moves the item's status-change time (ctime) past it
    /// (writes, renames, attributes, entries added or removed in a folder); reading never does. An item that is gone
    /// can't be checked and always counts.
    bool stale(const StreamInfo& s, const std::string& path) {
        struct stat st {};
        if (::lstat(path.c_str(), &st) != 0) {
            return false;
        }
        if (!before(st.st_ctimespec, s.started)) {
            return false;
        }
        sink_.note("fsevent " + std::to_string(s.id) + " stale " + path);
        return true;
    }

    WatchSink& sink_;
    dispatch_queue_t queue_ = nullptr;
    std::mutex mutex_;
    std::map<int, FSEventStreamRef> streams_;
    std::map<std::string, int> ids_;
    std::set<int> live_;
    bool stopped_ = false;
    std::atomic<int> next_id_{1};
};

}  // namespace

std::unique_ptr<WatchBackend> make_watch_backend(Jobs&, WatchSink& sink, JobHandle&) {
    auto backend = std::make_unique<FsEventsBackend>(sink);
    if (!backend->ok()) {
        return nullptr;
    }
    return backend;
}

}  // namespace fileem::platform
