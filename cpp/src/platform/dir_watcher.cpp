#include "platform/dir_watcher.h"

#include <algorithm>
#include <condition_variable>
#include <deque>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <string_view>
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

std::mutex g_hook_mutex;
std::function<void(const fs::path&, const std::string&)> g_registration_hook;

void registration_hook(const fs::path& dir, const std::string& stage) {
    std::function<void(const fs::path&, const std::string&)> hook;
    {
        const std::lock_guard lock(g_hook_mutex);
        hook = g_registration_hook;
    }
    if (hook) {
        hook(dir, stage);
    }
}

}  // namespace

struct DirWatcher::Impl final : WatchSink {
    Impl(Jobs& j, Dispatcher& d, std::chrono::milliseconds deb) : jobs(j), dispatcher(d), debounce(deb) {}

    Jobs& jobs;
    Dispatcher& dispatcher;
    const std::chrono::milliseconds debounce;

    // `mutex` guards the entries and the bookkeeping below; the backend's callbacks take it too. It is never held
    // while the backend or the file system is called: a registration on a hung mount must not keep a close on the UI
    // thread waiting, and removing a Windows watch joins its thread, which may be waiting for `mutex` in changed().
    // Since registrations and removals run side by side, a registration checks after its OS call whether a removal
    // closed the OS watch it was given (the OS gives the same watch for the same folder) and adds it again.
    std::mutex mutex;
    std::condition_variable settled;  // a removal or a registration finished
    std::map<fs::path, std::shared_ptr<Entry>> entries;
    std::unique_ptr<WatchBackend> backend;
    JobHandle backend_job;
    std::atomic<bool> stopped{false};  // the DirWatcher is gone: nothing more is registered

    /// A registration between its OS call and recording the result: the OS watches removed meanwhile.
    struct Adding {
        fs::path dir;
        std::set<int> removed;
    };
    std::vector<std::shared_ptr<Adding>> adding;
    std::multiset<int> removing;  // OS watches being removed right now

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

    // ---- the OS watches; `mutex` held unless said otherwise ----

    /// Whether an entry still uses OS watch `id`, or it is being removed already.
    bool taken(int id) const {
        return removing.count(id) > 0 ||
               std::any_of(entries.begin(), entries.end(), [id](const auto& kv) { return kv.second->id == id; });
    }

    /// Marks OS watch `id` for removal unless an entry uses it; finish_removals does it, without the lock.
    void drop_if_unused(int id, std::vector<int>& drops) {
        if (id >= 0 && !taken(id)) {
            removing.insert(id);
            drops.push_back(id);
        }
    }

    /// Without the lock: removes the OS watches drop_if_unused marked.
    void finish_removals(const std::vector<int>& ids) {
        if (ids.empty()) {
            return;
        }
        for (const int id : ids) {
            note("close " + std::to_string(id));
            if (backend) {
                backend->remove(id);
            }
        }
        const std::lock_guard lock(mutex);
        for (const int id : ids) {
            if (const auto it = removing.find(id); it != removing.end()) {
                removing.erase(it);
            }
            for (const auto& a : adding) {
                a->removed.insert(id);
            }
        }
        settled.notify_all();
    }

    /// Adds the OS watch of `dir` with `lock` released (it touches the file system); called and returns with it held.
    /// nullopt when the folder can't be watched. The id returned is not being removed.
    std::optional<int> add_os_watch(const fs::path& dir, std::unique_lock<std::mutex>& lock) {
        auto me = std::make_shared<Adding>();
        me->dir = dir;
        adding.push_back(me);
        std::optional<int> id;
        for (int attempt = 0;; ++attempt) {
            me->removed.clear();
            lock.unlock();
            registration_hook(dir, "add");
            id = backend->add(dir);
            registration_hook(dir, "added");
            lock.lock();
            if (!id || (removing.count(*id) == 0 && me->removed.count(*id) == 0)) {
                break;
            }
            // a removal closed (or is closing) the watch the OS gave us: once it is done, a new one is made
            const int closed = *id;
            settled.wait(lock, [&] { return removing.count(closed) == 0; });
            if (attempt == 5) {
                id.reset();
                break;
            }
        }
        adding.erase(std::remove(adding.begin(), adding.end(), me), adding.end());
        settled.notify_all();
        return id;
    }

    /// Records the OS watch `id` (for the folder with `identity`) on the entry of `dir`, the one the watch was asked
    /// for (`want`, or whichever is there when null); the watches that are no longer used go into `drops`.
    void record(const fs::path& dir, const std::shared_ptr<Entry>& want, std::optional<int> id,
                const std::string& identity, std::vector<int>& drops) {
        const auto it = entries.find(dir);
        const std::shared_ptr<Entry> slot = it == entries.end() ? nullptr : it->second;
        if (want && slot != want) {  // its listeners all closed meanwhile
            if (id) {
                drop_if_unused(*id, drops);
            }
            return;
        }
        if (!slot || !id) {
            return;
        }
        if (slot->id == *id) {
            slot->identity = identity;
            return;
        }
        // new, or its folder was deleted (and maybe created again at the same path): the old watch goes
        const int old = slot->id;
        slot->id = *id;
        slot->identity = identity;
        drop_if_unused(old, drops);
    }

    void unregister(const std::shared_ptr<Entry>& entry, const std::shared_ptr<Listener>& listener) {
        listener->closed = true;
        std::vector<int> drops;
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
            drop_if_unused(entry->id, drops);
        }
        if (!drops.empty()) {
            note("unwatch " + entry->dir.string());
        }
        finish_removals(drops);
    }

    // what happened to the OS watches, newest last (diagnostics: DirWatcher::events)
    std::mutex log_mutex;
    std::deque<std::string> log;
    void note(const std::string& what) override {
        const std::lock_guard lock(log_mutex);
        log.push_back(what);
        if (log.size() > 200) {
            log.pop_front();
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
    impl_->stopped = true;  // registrations still under way on jobs (they keep impl_ alive) add nothing more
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

void DirWatcher::set_registration_hook(std::function<void(const fs::path&, const std::string&)> hook) {
    const std::lock_guard lock(g_hook_mutex);
    g_registration_hook = std::move(hook);
}

WatchHandle DirWatcher::watch(const fs::path& asked, std::function<void()> on_change) {
    return register_watch(impl_, asked, std::move(on_change));
}

WatchRegistrar DirWatcher::registrar() const {
    return WatchRegistrar(impl_);
}

WatchHandle WatchRegistrar::watch(const fs::path& dir, std::function<void()> on_change) const {
    const auto impl = impl_.lock();
    if (!impl) {
        return {};
    }
    return DirWatcher::register_watch(impl, dir, std::move(on_change));
}

bool WatchRegistrar::alive() const {
    const auto impl = impl_.lock();
    return impl && !impl->stopped;
}

WatchHandle DirWatcher::register_watch(const std::shared_ptr<Impl>& impl, const fs::path& asked,
                                       std::function<void()> on_change) {
    if (!impl->backend || impl->stopped) {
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
    state->impl = impl;
    state->listener = listener;
    // the entry of `dir` with this listener on it (made when missing)
    const auto attach = [&] {
        auto& entry = impl->entries[dir];
        if (!entry) {
            entry = std::make_shared<Entry>();
            entry->dir = dir;
        }
        entry->listeners.push_back(listener);
        state->entry = entry;
        return WatchHandle(std::move(state));
    };

    registration_hook(dir, "identity");
    const std::string identity = impl->backend->identity(dir);
    std::vector<int> drops;
    WatchHandle handle;
    {
        std::unique_lock lock(impl->mutex);
        const auto it = impl->entries.find(dir);
        if (it != impl->entries.end() && it->second->id >= 0 && it->second->identity == identity) {
            return attach();
        }
        // New, or its folder was deleted (and maybe created again at the same path): a new OS watch; the listeners
        // of the old folder stay on the entry.
        const auto id = impl->add_os_watch(dir, lock);
        impl->note("watch " + dir.string() + " " + (id ? std::to_string(*id) : "-"));
        if (id) {
            handle = attach();  // makes the entry when missing
            impl->record(dir, nullptr, id, identity, drops);
        } else if (const auto old = impl->entries.find(dir);
                   old != impl->entries.end() && old->second->id >= 0 && old->second->identity != identity) {
            // the folder went away: its watch goes, the listeners stay on the entry for a later registration
            const int gone = old->second->id;
            old->second->id = -1;
            impl->drop_if_unused(gone, drops);
        }
    }
    impl->finish_removals(drops);
    return handle;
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

namespace {

std::string_view without_trailing_slash(std::string_view p) {
    while (p.size() > 1 && p.back() == '/') {
        p.remove_suffix(1);
    }
    return p;
}

}  // namespace

bool fsevent_is_folder(const std::string& dir, const std::string& event_path) {
    return without_trailing_slash(dir) == without_trailing_slash(event_path);
}

bool fsevent_concerns(const std::string& dir, const std::string& event_path) {
    const std::string_view d = without_trailing_slash(dir);
    const std::string_view e = without_trailing_slash(event_path);
    if (e == d) {
        return true;
    }
    const std::size_t prefix = d == "/" ? 1 : d.size() + 1;  // "dir/"
    if (e.size() <= prefix || e.substr(0, d.size()) != d || (d != "/" && e[d.size()] != '/')) {
        return false;
    }
    return e.find('/', prefix) == std::string_view::npos;  // a child, not a grandchild
}

}  // namespace fileem::platform
