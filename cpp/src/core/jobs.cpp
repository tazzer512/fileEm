#include "core/jobs.h"

#include <algorithm>

namespace fileem {

namespace {
thread_local Jobs::Kind g_kind = Jobs::Kind::None;
}

void JobHandle::cancel() {
    if (state_) {
        state_->source.request_stop();
    }
}

bool JobHandle::cancelled() const {
    return state_ && state_->source.stop_requested();
}

bool JobHandle::finished() const {
    if (!state_) {
        return true;
    }
    const std::lock_guard lock(state_->mutex);
    return state_->finished;
}

bool JobHandle::wait(std::chrono::milliseconds timeout) const {
    if (!state_) {
        return true;
    }
    std::unique_lock lock(state_->mutex);
    return state_->done.wait_for(lock, timeout, [this] { return state_->finished; });
}

Jobs::~Jobs() {
    std::vector<std::unique_ptr<Entry>> entries;
    {
        const std::lock_guard lock(mutex_);
        entries.swap(entries_);
    }
    for (auto& entry : entries) {
        entry->state->source.request_stop();
    }
    // I/O jobs share one deadline; one stuck in the kernel (a dead mount) must not keep the process alive
    const auto deadline = std::chrono::steady_clock::now() + io_exit_wait_;
    for (auto& entry : entries) {
        if (entry->kind == Kind::Operation) {
            continue;
        }
        bool ended = false;
        {
            std::unique_lock lock(entry->state->mutex);
            ended = entry->state->done.wait_until(lock, deadline, [&] { return entry->state->finished; });
        }
        if (ended) {
            entry->thread.join();
        } else {
            entry->thread.detach();  // it holds the shared state only; it was cancelled, so it posts nothing
        }
    }
    for (auto& entry : entries) {
        if (entry->kind == Kind::Operation) {
            entry->thread.join();
        }
    }
    link_->close();
}

void GuardedDispatcher::post(std::function<void()> task) {
    const std::lock_guard lock(mutex_);
    if (target_ != nullptr) {
        target_->post(std::move(task));
    }
}

bool GuardedDispatcher::is_ui_thread() const {
    const std::lock_guard lock(mutex_);
    return target_ != nullptr && target_->is_ui_thread();
}

void GuardedDispatcher::close() {
    const std::lock_guard lock(mutex_);
    target_ = nullptr;
}

Jobs::Kind Jobs::current_kind() {
    return g_kind;
}

void Jobs::set_current_kind(Kind kind) {
    g_kind = kind;
}

void Jobs::reap() {
    std::vector<std::unique_ptr<Entry>> done;
    {
        const std::lock_guard lock(mutex_);
        const auto first_done = std::stable_partition(entries_.begin(), entries_.end(), [](const auto& entry) {
            const std::lock_guard state_lock(entry->state->mutex);
            return !entry->state->finished;
        });
        for (auto it = first_done; it != entries_.end(); ++it) {
            done.push_back(std::move(*it));
        }
        entries_.erase(first_done, entries_.end());
    }
    for (auto& entry : done) {
        entry->thread.join();  // the function returned; the thread is only leaving
    }
}

}  // namespace fileem
