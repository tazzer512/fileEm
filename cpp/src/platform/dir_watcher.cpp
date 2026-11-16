#include "platform/dir_watcher.h"

#include <algorithm>
#include <condition_variable>
#include <deque>
#include <map>
#include <mutex>
#include <vector>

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
        const bool shared =
            id < 0 || std::any_of(entries.begin(), entries.end(), [id](const auto& kv) { return kv.second->id == id; });
        if (!shared && backend) {
            backend->remove(id);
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
    const std::string identity = impl_->backend->identity(dir);
    auto listener = std::make_shared<Listener>();
    listener->fn = std::move(on_change);

    const std::lock_guard lock(impl_->mutex);
    auto& slot = impl_->entries[dir];
    if (slot && slot->id >= 0 && slot->identity == identity) {
        slot->listeners.push_back(listener);
    } else {
        // New, or its folder was deleted (and maybe created again at the same path): a new OS
        // watch; the listeners of the old folder stay on the entry.
        const int old_id = slot ? slot->id : -1;
        const auto id = impl_->backend->add(dir);
        if (old_id >= 0 && (!id || *id != old_id)) {
            const bool used = std::any_of(impl_->entries.begin(), impl_->entries.end(),
                                          [&](const auto& kv) { return kv.second != slot && kv.second->id == old_id; });
            if (!used) {
                impl_->backend->remove(old_id);  // the folder was replaced, not deleted
            }
        }
        if (!id) {
            if (!slot || slot->listeners.empty()) {
                impl_->entries.erase(dir);
            }
            return {};
        }
        if (!slot) {
            slot = std::make_shared<Entry>();
            slot->dir = dir;
        }
        slot->id = *id;
        slot->identity = identity;
        slot->listeners.push_back(listener);
    }
    auto state = std::make_shared<WatchHandle::State>();
    state->impl = impl_;
    state->entry = slot;
    state->listener = std::move(listener);
    return WatchHandle(std::move(state));
}

void DirWatcher::report_dropped_events() {
    impl_->dropped();
}

std::size_t DirWatcher::watched_folders() const {
    const std::lock_guard lock(impl_->mutex);
    return impl_->entries.size();
}

}  // namespace fileem::platform
