// Windows backend: ReadDirectoryChangesW, one thread per watched folder. The folder is opened with
// FILE_SHARE_DELETE, so renaming or deleting it is not blocked by our own watch (a folder *inside* a renamed one is:
// see DirWatcher::release_under). add() returns once the watch's thread asked for the first changes: Windows records
// changes only from then on, and a change made right after watch() returned was lost. The reads are issued by that
// thread, never by add()'s caller: Windows cancels a thread's pending I/O when the thread ends (the caller is often a
// short job), which ended the watch while its folder stayed open and blocked renaming the folders around it.
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <atomic>
#include <future>
#include <map>
#include <mutex>
#include <thread>

#include "platform/dir_watcher_backend.h"

namespace fileem::platform {

namespace {

class WindowsBackend final : public WatchBackend {
public:
    explicit WindowsBackend(WatchSink& sink) : sink_(sink) {}
    ~WindowsBackend() override { stop(); }

    std::optional<int> add(const std::filesystem::path& dir) override {
        const std::lock_guard lock(mutex_);
        for (auto it = watches_.begin(); it != watches_.end();) {
            if (it->second->dir != dir) {
                ++it;
            } else if (it->second->ended) {
                finish(*it->second);  // its folder went away (reported as gone): never hand it out again
                it = watches_.erase(it);
            } else {
                return it->first;
            }
        }
        HANDLE handle =
            ::CreateFileW(dir.c_str(), FILE_LIST_DIRECTORY, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                          nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OVERLAPPED, nullptr);
        if (handle == INVALID_HANDLE_VALUE) {
            return std::nullopt;
        }
        // FILE_LIST_DIRECTORY opens a plain file too (it means read access there): only folders are watched
        BY_HANDLE_FILE_INFORMATION info{};
        if (!::GetFileInformationByHandle(handle, &info) || (info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0) {
            ::CloseHandle(handle);
            return std::nullopt;
        }
        auto w = std::make_unique<Watch>();
        w->dir = dir;
        w->handle = handle;
        w->stop_event = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);
        w->ov.hEvent = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);
        const int id = next_id_++;
        Watch* raw = w.get();
        std::promise<bool> asked;
        std::future<bool> first_read = asked.get_future();
        w->thread = std::thread([this, raw, id, asked = std::move(asked)]() mutable { loop(*raw, id, asked); });
        if (!first_read.get()) {
            finish(*w);
            return std::nullopt;
        }
        watches_[id] = std::move(w);
        return id;
    }

    void remove(int id) override {
        std::unique_ptr<Watch> w;
        {
            const std::lock_guard lock(mutex_);
            const auto it = watches_.find(id);
            if (it == watches_.end()) {
                return;
            }
            w = std::move(it->second);
            watches_.erase(it);
        }
        finish(*w);
    }

    std::string identity(const std::filesystem::path&) override { return {}; }

    void stop() override {
        std::map<int, std::unique_ptr<Watch>> all;
        {
            const std::lock_guard lock(mutex_);
            all.swap(watches_);
        }
        for (auto& [id, w] : all) {
            finish(*w);
        }
    }

private:
    struct Watch {
        std::filesystem::path dir;
        HANDLE handle = INVALID_HANDLE_VALUE;
        HANDLE stop_event = nullptr;
        std::atomic<bool> ended{false};  // the thread stopped on its own: the folder went away
        OVERLAPPED ov{};
        alignas(DWORD) char buffer[64 * 1024];
        std::thread thread;
    };

    /// Asks for the next batch of changes (asynchronously, into w.buffer).
    static bool read(Watch& w) {
        constexpr DWORD filter = FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_DIR_NAME |
                                 FILE_NOTIFY_CHANGE_ATTRIBUTES | FILE_NOTIFY_CHANGE_SIZE |
                                 FILE_NOTIFY_CHANGE_LAST_WRITE | FILE_NOTIFY_CHANGE_CREATION;
        ::ResetEvent(w.ov.hEvent);
        return ::ReadDirectoryChangesW(w.handle, w.buffer, sizeof w.buffer, FALSE, filter, nullptr, &w.ov, nullptr) !=
               FALSE;
    }

    static void finish(Watch& w) {
        ::SetEvent(w.stop_event);
        if (w.thread.joinable()) {
            w.thread.join();
        }
        ::CloseHandle(w.stop_event);
        ::CloseHandle(w.ov.hEvent);
        if (w.handle != INVALID_HANDLE_VALUE) {
            ::CloseHandle(w.handle);
        }
    }

    /// The watch is over without being asked to stop: the folder is let go at once (an open handle keeps the folders
    /// around it from being renamed), and the watcher is told.
    void end(Watch& w, int id) {
        ::CloseHandle(w.handle);
        w.handle = INVALID_HANDLE_VALUE;
        w.ended = true;
        sink_.gone(id);
    }

    void loop(Watch& w, int id, std::promise<bool>& asked) {
        const bool first = read(w);
        if (!first) {
            ::CloseHandle(w.handle);
            w.handle = INVALID_HANDLE_VALUE;
        }
        asked.set_value(first);  // add() waits for this; it closes the rest when the read failed
        if (!first) {
            return;
        }
        for (;;) {
            const HANDLE waits[2] = {w.ov.hEvent, w.stop_event};
            if (::WaitForMultipleObjects(2, waits, FALSE, INFINITE) != WAIT_OBJECT_0) {
                ::CancelIoEx(w.handle, &w.ov);
                DWORD ignored = 0;
                ::GetOverlappedResult(w.handle, &w.ov, &ignored, TRUE);
                break;
            }
            DWORD bytes = 0;
            if (!::GetOverlappedResult(w.handle, &w.ov, &bytes, FALSE)) {
                end(w, id);  // the folder was deleted or its volume went away
                break;
            }
            if (bytes == 0) {
                sink_.dropped();  // the buffer overflowed: events were lost
            } else {
                sink_.changed(id);
            }
            if (!read(w)) {
                end(w, id);
                break;
            }
        }
    }

    WatchSink& sink_;
    std::mutex mutex_;
    std::map<int, std::unique_ptr<Watch>> watches_;
    int next_id_ = 1;
};

}  // namespace

std::unique_ptr<WatchBackend> make_watch_backend(Jobs&, WatchSink& sink, JobHandle&) {
    return std::make_unique<WindowsBackend>(sink);
}

}  // namespace fileem::platform
#endif
