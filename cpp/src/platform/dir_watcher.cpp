#include "platform/dir_watcher.h"

#include <algorithm>
#include <condition_variable>
#include <deque>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <thread>
#include <vector>

#include "core/fs_util.h"
#include "platform/dir_watcher_backend.h"

namespace fileem::platform {

namespace fs = std::filesystem;

namespace {

struct Listener {
    std::function<void()> fn;
    std::atomic<bool> closed{false};
};

struct Entry {
    fs::path dir;
    int id = -1;
    std::string identity;
    bool pending = false;
    std::vector<std::shared_ptr<Listener>> listeners;
};

}  // namespace

struct DirWatcher::Impl final : WatchSink {
    Impl(Jobs& j, Dispatcher& d, std::chrono::milliseconds deb) : jobs(j), dispatcher(d), debounce(deb) {}

    Jobs& jobs;
    Dispatcher& dispatcher;
    const std::chrono::milliseconds debounce;

    // Two locks. `registering` serialises what changes the OS watches (watch, close, release, give back) and is held
    // while the backend is called; `mutex` guards the entries and is all the backend's callbacks take. The backend is
    // never called with `mutex` held: removing a Windows watch joins its thread, which may be waiting for `mutex` in
    // changed() (a deadlock).
    std::mutex registering;
    std::mutex mutex;
    std::map<fs::path, std::shared_ptr<Entry>> entries;
    std::unique_ptr<WatchBackend> backend;
    JobHandle backend_job;

    // the debounce thread: a FIFO of (deadline, entry); the debounce is constant, so it is sorted
    struct Due {
        std::chrono::steady_clock::time_point at;
        std::shared_ptr<Entry> entry;
    };
    std::condition_variable_any due_cv;
    std::deque<Due> due;
    JobHandle debounce_job;

    // called with `mutex` held
    void schedule(const std::shared_ptr<Entry>& e) {
        if (e->pending) {
            return;
        }
        e->pending = true;
        due.push_back({std::chrono::steady_clock::now() + debounce, e});
        due_cv.notify_all();
    }

    void changed(int id) override {
        const std::lock_guard lock(mutex);
        for (auto& [dir, e] : entries) {
            if (e->id == id) {
                schedule(e);
            }
        }
    }

    void gone(int id) override {
        const std::lock_guard lock(mutex);
        for (auto& [dir, e] : entries) {
            if (e->id == id) {
                e->id = -1;  // the next registration of this path makes a new watch
                schedule(e);
            }
        }
    }

    void dropped() override {
        const std::lock_guard lock(mutex);
        for (auto& [dir, e] : entries) {
            schedule(e);
        }
    }

    void debounce_loop(std::stop_token token) {
        std::unique_lock lock(mutex);
        while (!token.stop_requested()) {
            if (due.empty()) {
                due_cv.wait(lock, token, [&] { return !due.empty(); });
                continue;
            }
            const auto at = due.front().at;
            if (std::chrono::steady_clock::now() < at) {
                due_cv.wait_until(lock, token, at, [] { return false; });
                continue;
            }
            auto e = std::move(due.front().entry);
            due.pop_front();
            e->pending = false;
            std::vector<std::shared_ptr<Listener>> listeners = e->listeners;
            if (listeners.empty()) {
                continue;
            }
            dispatcher.post([listeners = std::move(listeners)] {
                for (const auto& l : listeners) {
                    if (!l->closed) {
                        l->fn();
                    }
                }
            });
        }
    }

    void unregister(const std::shared_ptr<Entry>& entry, const std::shared_ptr<Listener>& listener) {
        listener->closed = true;
        const std::lock_guard reg(registering);
        int unused = -1;
        {
            const std::lock_guard lock(mutex);
            auto& ls = entry->listeners;
            ls.erase(std::remove(ls.begin(), ls.end(), listener), ls.end());
            if (!ls.empty()) {
                return;
            }
            const auto it = entries.find(entry->dir);
            if (it == entries.end() || it->second != entry) {
                return;
            }
            entries.erase(it);
            // the OS gives one watch per folder: another path to it (a bind mount) may share it
            const int id = entry->id;
            const bool shared = id < 0 || std::any_of(entries.begin(), entries.end(),
                                                      [id](const auto& kv) { return kv.second->id == id; });
            if (!shared) {
                unused = id;
            }
        }
        if (unused >= 0 && backend) {
            note("close " + std::to_string(unused) + " " + entry->dir.string());
            backend->remove(unused);
        }
    }

    // Paths released for a change (see DirWatcher::release_under), guarded by `registering`: a watch asked for below
    // one meanwhile (a tab or the tree registers on a job) gets its entry but no OS watch until it is given back, or
    // it would hold the folder open again.
    std::multiset<fs::path> released_roots;

    // what happened to the OS watches, newest last (diagnostics: DirWatcher::events)
    std::mutex log_mutex;
    std::deque<std::string> log;
    void note(const std::string& what) {
        const std::lock_guard lock(log_mutex);
        log.push_back(what);
        if (log.size() > 200) {
            log.pop_front();
        }
    }

    bool under_released(const fs::path& dir) const {
        return std::any_of(released_roots.begin(), released_roots.end(),
                           [&](const fs::path& root) { return fs_util::is_same_or_inside(dir, root); });
    }

    /// Closes the OS watches on `path` and below and keeps new ones out until give_back; the real path released.
    fs::path release(const fs::path& path) {
        std::error_code ec;
        fs::path real = fs::canonical(path, ec);  // as watch() keys them (weakly_canonical may spell it otherwise)
        if (ec) {
            real = path;
        }
        const std::lock_guard reg(registering);
        released_roots.insert(real);
        note("release " + real.string());
        std::set<int> ids;
        {
            const std::lock_guard lock(mutex);
            for (const auto& [dir, e] : entries) {
                if (e->id >= 0 && fs_util::is_same_or_inside(dir, real)) {
                    ids.insert(e->id);
                }
            }
            for (const auto& [dir, e] : entries) {
                if (ids.count(e->id) > 0) {  // also another path to the same folder
                    e->id = -1;
                }
            }
        }
        if (backend) {
            for (const int id : ids) {
                note("released " + std::to_string(id));
                backend->remove(id);
            }
        }
        return real;
    }

    /// Ends the release of `root`: the folders below it still wanted are watched again and reported changed (what
    /// happened to them meanwhile went unseen).
    void give_back(const fs::path& root) {
        const std::lock_guard reg(registering);
        if (const auto it = released_roots.find(root); it != released_roots.end()) {
            released_roots.erase(it);
        }
        note("give back " + root.string());
        std::vector<std::shared_ptr<Entry>> wanted;
        {
            const std::lock_guard lock(mutex);
            for (const auto& [dir, e] : entries) {
                if (e->id < 0 && !e->listeners.empty() && fs_util::is_same_or_inside(dir, root) &&
                    !under_released(dir)) {
                    wanted.push_back(e);
                }
            }
        }
        for (const auto& e : wanted) {
            std::error_code ec;
            std::optional<int> id;
            std::string identity;
            if (backend && fs::is_directory(e->dir, ec)) {
                identity = backend->identity(e->dir);
                id = backend->add(e->dir);
            }
            note("again " + e->dir.string() + " " + (id ? std::to_string(*id) : "-"));
            const std::lock_guard lock(mutex);
            if (id) {
                e->id = *id;
                e->identity = identity;
            }
            schedule(e);
        }
    }

    WatchHandle make_handle(const std::shared_ptr<Entry>& entry, const std::shared_ptr<Listener>& listener);
};

struct WatchHandle::State {
    std::weak_ptr<DirWatcher::Impl> impl;
    std::shared_ptr<Entry> entry;
    std::shared_ptr<Listener> listener;
};

WatchHandle::WatchHandle(WatchHandle&& other) noexcept : state_(std::move(other.state_)) {}

WatchHandle& WatchHandle::operator=(WatchHandle&& other) noexcept {
    if (this != &other) {
        close();
        state_ = std::move(other.state_);
    }
    return *this;
}

void WatchHandle::close() {
    const auto state = std::move(state_);
    state_.reset();
    if (!state) {
        return;
    }
    state->listener->closed = true;
    if (const auto impl = state->impl.lock()) {
        impl->unregister(state->entry, state->listener);
    }
}

DirWatcher::DirWatcher(Jobs& jobs, Dispatcher& dispatcher, std::chrono::milliseconds debounce)
    : impl_(std::make_shared<Impl>(jobs, dispatcher, debounce)) {
    impl_->backend = make_watch_backend(jobs, *impl_, impl_->backend_job);
    impl_->debounce_job = jobs.io([impl = impl_.get()](std::stop_token token) { impl->debounce_loop(token); }, [] {});
}

DirWatcher::~DirWatcher() {
    impl_->debounce_job.cancel();
    impl_->due_cv.notify_all();
    if (impl_->backend) {
        impl_->backend->stop();
    }
    impl_->backend_job.cancel();
    impl_->debounce_job.wait(std::chrono::seconds(5));
    impl_->backend_job.wait(std::chrono::seconds(5));
    {
        const std::lock_guard lock(impl_->mutex);
        for (auto& [dir, e] : impl_->entries) {
            for (auto& l : e->listeners) {
                l->closed = true;
            }
        }
    }
    impl_.reset();  // handles keep only a weak reference
}

WatchHandle DirWatcher::watch(const fs::path& asked, std::function<void()> on_change) {
    if (!impl_->backend) {
        return {};
    }
    std::error_code ec;
    // by real path: a folder opened through a link and directly is one folder, and the OS has one
    // watch for it
    const fs::path dir = fs::canonical(asked, ec);
    if (ec) {
        return {};
    }
    auto listener = std::make_shared<Listener>();
    listener->fn = std::move(on_change);
    auto state = std::make_shared<WatchHandle::State>();
    state->impl = impl_;
    state->listener = listener;

    const std::lock_guard reg(impl_->registering);
    if (impl_->under_released(dir)) {
        impl_->note("deferred " + dir.string());
        // a change to it is under way: watched when it is given back
        const std::lock_guard lock(impl_->mutex);
        auto& entry = impl_->entries[dir];
        if (!entry) {
            entry = std::make_shared<Entry>();
            entry->dir = dir;
        }
        entry->listeners.push_back(listener);
        state->entry = entry;
        return WatchHandle(std::move(state));
    }
    const std::string identity = impl_->backend->identity(dir);
    std::shared_ptr<Entry> slot;
    int old_id = -1;
    {
        const std::lock_guard lock(impl_->mutex);
        const auto it = impl_->entries.find(dir);
        if (it != impl_->entries.end()) {
            slot = it->second;
            if (slot->id >= 0 && slot->identity == identity) {
                slot->listeners.push_back(listener);
                state->entry = slot;
                return WatchHandle(std::move(state));
            }
            old_id = slot->id;
        }
    }
    // New, or its folder was deleted (and maybe created again at the same path): a new OS watch; the listeners of
    // the old folder stay on the entry.
    const auto id = impl_->backend->add(dir);
    impl_->note("watch " + dir.string() + " " + (id ? std::to_string(*id) : "-"));
    if (old_id >= 0 && (!id || *id != old_id)) {
        bool used = false;
        {
            const std::lock_guard lock(impl_->mutex);
            used = std::any_of(impl_->entries.begin(), impl_->entries.end(),
                               [&](const auto& kv) { return kv.second != slot && kv.second->id == old_id; });
            if (slot) {
                slot->id = -1;
            }
        }
        if (!used) {
            impl_->backend->remove(old_id);  // the folder was replaced, not deleted
        }
    }
    const std::lock_guard lock(impl_->mutex);
    if (!id) {
        return {};
    }
    if (!slot) {
        slot = std::make_shared<Entry>();
        slot->dir = dir;
        impl_->entries[dir] = slot;
    }
    slot->id = *id;
    slot->identity = identity;
    slot->listeners.push_back(listener);
    state->entry = slot;
    return WatchHandle(std::move(state));
}

std::error_code retry_while_busy(const std::function<std::error_code()>& attempt) {
    const auto start = std::chrono::steady_clock::now();
    for (;;) {
        const std::error_code ec = attempt();
        if (!DirWatcher::kReleaseToChange || ec != std::errc::permission_denied ||
            std::chrono::steady_clock::now() - start > std::chrono::seconds(1)) {
            return ec;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
}

std::shared_ptr<void> DirWatcher::release_under(const fs::path& path) {
    return release_under(impl_, path);
}

std::shared_ptr<void> DirWatcher::release_under(const std::shared_ptr<Impl>& impl, const fs::path& path) {
    if (!kReleaseToChange || !impl) {
        return nullptr;
    }
    // a real object (a shared_ptr<void>(nullptr, deleter) would test as empty): its destruction gives them back
    struct Token {
        std::weak_ptr<Impl> impl;
        fs::path root;
        ~Token() {
            if (const auto alive = impl.lock()) {
                alive->give_back(root);
            }
        }
    };
    auto token = std::make_shared<Token>();
    token->root = impl->release(path);
    token->impl = impl;
    return token;
}

std::function<std::shared_ptr<void>(const fs::path&)> DirWatcher::releaser() const {
    return [weak = std::weak_ptr<Impl>(impl_)](const fs::path& path) -> std::shared_ptr<void> {
        return release_under(weak.lock(), path);
    };
}

void DirWatcher::report_dropped_events() {
    impl_->dropped();
}

std::vector<std::string> DirWatcher::events() const {
    const std::lock_guard lock(impl_->log_mutex);
    return {impl_->log.begin(), impl_->log.end()};
}

void DirWatcher::note(const std::string& what) {
    impl_->note(what);
}

std::vector<fs::path> DirWatcher::watched_dirs() const {
    const std::lock_guard lock(impl_->mutex);
    std::vector<fs::path> out;
    for (const auto& [dir, e] : impl_->entries) {
        if (e->id >= 0) {
            out.push_back(dir);
        }
    }
    return out;
}

std::size_t DirWatcher::watched_folders() const {
    const std::lock_guard lock(impl_->mutex);
    return impl_->entries.size();
}

}  // namespace fileem::platform
