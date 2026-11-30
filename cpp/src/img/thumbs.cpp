#include "img/thumbs.h"

#include <algorithm>
#include <chrono>
#include <map>

#include "core/view_mode.h"
#include "img/decode.h"

namespace fileem::img::thumbs {

namespace {

std::int64_t millis(const std::optional<FileTime>& t) {
    return t ? t->time_since_epoch().count() : 0;
}

}  // namespace

int load_size(int px) {
    const long long next = (static_cast<long long>(px) + 31) / 32 * 32;
    return static_cast<int>(std::max<long long>(48, std::min<long long>(view::kMaxIcon, next)));
}

bool supports(const FileEntry& e) {
    if (e.is_directory() || e.size() <= 0) {
        return false;
    }
    const auto format = format_of(e.extension());
    return format && static_cast<std::uint64_t>(e.size()) <= max_file_size(*format);
}

std::size_t KeyHash::operator()(const Key& k) const {
    std::size_t h = std::filesystem::hash_value(k.path);
    const auto mix = [&h](std::size_t v) { h ^= v + 0x9e3779b97f4a7c15ull + (h << 6) + (h >> 2); };
    mix(std::hash<std::int64_t>()(k.size));
    mix(std::hash<std::int64_t>()(k.modified));
    mix(std::hash<int>()(k.load));
    return h;
}

Key key_of(const FileEntry& e, int px) {
    return {e.path(), e.size(), millis(e.modified()), load_size(px)};
}

struct Workers::State {
    std::mutex mutex;
    std::condition_variable wake;
    std::condition_variable exited;
    // owner -> its wishes, in the order the owners first asked
    std::vector<std::pair<const void*, std::vector<Wish>>> wishes;
    std::map<std::size_t, std::stop_source> busy_stops;  // by running id
    std::vector<std::pair<Key, std::size_t>> busy;       // key and id of the running decodes
    std::vector<Done> done;
    std::vector<std::pair<std::filesystem::path, int>> log;
    std::function<void()> notify;
    Decoder decoder;
    bool quit = false;
    int alive = 0;
    std::size_t next_id = 1;

    bool is_wanted(const Key& key) const {
        for (const auto& [owner, list] : wishes) {
            static_cast<void>(owner);
            for (const Wish& w : list) {
                if (w.key == key) {
                    return true;
                }
            }
        }
        return false;
    }
    bool is_busy(const Key& key) const {
        return std::any_of(busy.begin(), busy.end(), [&](const auto& b) { return b.first == key; });
    }
    bool is_done(const Key& key) const {
        return std::any_of(done.begin(), done.end(), [&](const Done& d) { return d.key == key; });
    }
    /// The first wish nobody works on.
    const Wish* next_wish() const {
        for (const auto& [owner, list] : wishes) {
            static_cast<void>(owner);
            for (const Wish& w : list) {
                if (!is_busy(w.key) && !is_done(w.key)) {
                    return &w;
                }
            }
        }
        return nullptr;
    }
};

namespace {

void run(const std::shared_ptr<Workers::State>& st);

}  // namespace

Workers::Workers(std::function<void()> notify, Decoder decoder, int threads) : state_(std::make_shared<State>()) {
    state_->notify = std::move(notify);
    state_->decoder = decoder ? std::move(decoder)
                              : Decoder([](const std::filesystem::path& p, int load, std::stop_token stop) {
                                    return img::decode(p, load, stop);
                                });
    state_->alive = threads;
    for (int i = 0; i < threads; ++i) {
        threads_.emplace_back([st = state_] { run(st); });
    }
}

namespace {

void run(const std::shared_ptr<Workers::State>& st) {
    std::unique_lock lock(st->mutex);
    while (!st->quit) {
        const Wish* wish = st->next_wish();
        if (wish == nullptr) {
            st->wake.wait(lock);
            continue;
        }
        const Key key = wish->key;
        const std::size_t id = st->next_id++;
        std::stop_source stop;
        st->busy.emplace_back(key, id);
        st->busy_stops[id] = stop;
        st->log.emplace_back(key.path, key.load);
        if (st->log.size() > 10000) {  // a test hook: it must not grow for the life of the window
            st->log.erase(st->log.begin(), st->log.begin() + 5000);
        }
        const auto decoder = st->decoder;
        lock.unlock();
        std::optional<Image> image;
        try {
            image = decoder(key.path, key.load, stop.get_token());
        } catch (...) {
            image.reset();  // one picture lost, not the app
        }
        lock.lock();
        st->busy.erase(std::remove_if(st->busy.begin(), st->busy.end(), [&](const auto& b) { return b.second == id; }),
                       st->busy.end());
        st->busy_stops.erase(id);
        // the wish is fulfilled (or failed, or stopped): the owner asks again if it still wants it
        for (auto& [owner, list] : st->wishes) {
            static_cast<void>(owner);
            list.erase(std::remove_if(list.begin(), list.end(), [&](const Wish& w) { return w.key == key; }), list.end());
        }
        st->done.push_back({key, std::move(image), stop.stop_requested()});
        if (st->notify) {
            st->notify();
        }
        st->wake.notify_all();
    }
    --st->alive;
    st->exited.notify_all();
}

}  // namespace

Workers::~Workers() {
    {
        const std::lock_guard lock(state_->mutex);
        state_->quit = true;
        state_->notify = nullptr;  // a thread that outlives us posts nowhere
        for (auto& [id, stop] : state_->busy_stops) {
            static_cast<void>(id);
            stop.request_stop();
        }
    }
    state_->wake.notify_all();
    std::unique_lock lock(state_->mutex);
    const bool all_exited =
        state_->exited.wait_for(lock, std::chrono::seconds(2), [&] { return state_->alive == 0; });
    lock.unlock();
    for (std::thread& t : threads_) {
        if (all_exited) {
            t.join();
        } else {
            t.detach();  // stuck in a read on a dead mount: it only touches the shared state
        }
    }
}

void Workers::want(const void* owner, std::vector<Wish> wishes) {
    {
        const std::lock_guard lock(state_->mutex);
        auto it = std::find_if(state_->wishes.begin(), state_->wishes.end(),
                               [&](const auto& w) { return w.first == owner; });
        if (wishes.empty()) {
            if (it != state_->wishes.end()) {
                state_->wishes.erase(it);
            }
        } else if (it != state_->wishes.end()) {
            it->second = std::move(wishes);
        } else {
            state_->wishes.emplace_back(owner, std::move(wishes));
        }
        // a running decode nobody wants any more stops (its result is neither kept nor a failure)
        for (const auto& [key, id] : state_->busy) {
            if (!state_->is_wanted(key)) {
                state_->busy_stops[id].request_stop();
            }
        }
    }
    state_->wake.notify_all();
}

std::vector<Workers::Done> Workers::take_done() {
    const std::lock_guard lock(state_->mutex);
    std::vector<Done> out;
    out.swap(state_->done);
    // a view may have wished a key again between its decode ending and this take (it wasn't in the cache or the
    // failures yet): once out of `done` such a wish looked new and the file was decoded twice. The caller now records
    // each result (or, for a stopped one, its views ask again), so none of these keys stays wished.
    for (auto& [owner, list] : state_->wishes) {
        static_cast<void>(owner);
        list.erase(std::remove_if(list.begin(), list.end(),
                                  [&](const Wish& w) {
                                      return std::any_of(out.begin(), out.end(), [&](const Done& d) { return d.key == w.key; });
                                  }),
                   list.end());
    }
    return out;
}

std::size_t Workers::waiting() const {
    const std::lock_guard lock(state_->mutex);
    std::size_t n = 0;
    for (const auto& [owner, list] : state_->wishes) {
        static_cast<void>(owner);
        for (const Wish& w : list) {
            if (!state_->is_busy(w.key) && !state_->is_done(w.key)) {
                ++n;
            }
        }
    }
    return n;
}

std::size_t Workers::running() const {
    const std::lock_guard lock(state_->mutex);
    return state_->busy.size();
}

std::vector<std::pair<std::filesystem::path, int>> Workers::started() const {
    const std::lock_guard lock(state_->mutex);
    return state_->log;
}

}  // namespace fileem::img::thumbs
