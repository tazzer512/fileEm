#pragma once
// The toolkit-free part of the thumbnails the icon views show (port of Thumbnails): which files get one,
// the key that tells one thumbnail from another (file, size, date and load size: a changed file gets a new
// entry), the LRU cache bounded by pixels, and the two worker threads that decode what the views want right now.
// Nothing here touches the disk on the UI thread; a decode nobody wants any more (scrolled out of view) is stopped.

#include <condition_variable>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <iterator>
#include <list>
#include <memory>
#include <mutex>
#include <optional>
#include <stop_token>
#include <thread>
#include <unordered_map>
#include <vector>

#include "core/file_entry.h"
#include "img/image.h"

namespace fileem::img::thumbs {

/// About 64 MB of decoded ARGB pixels.
inline constexpr std::uint64_t kPixelBudget = 16ull << 20;

/// The size a thumbnail for `px` pixels is loaded at: the next multiple of 32, at least 48, at most 320. The views
/// scale it, so dragging the size slider does not decode every image again for every pixel.
int load_size(int px);

/// Whether `e` is an image file worth decoding for a thumbnail (a known format, not too big for it).
bool supports(const FileEntry& e);

/// Identifies one thumbnail: a changed file (size, date) or another load size is another one.
struct Key {
    std::filesystem::path path;
    std::int64_t size = 0;
    std::int64_t modified = 0;
    int load = 0;
    bool operator==(const Key&) const = default;
};
struct KeyHash {
    std::size_t operator()(const Key& k) const;
};
/// The thumbnail of `e` for icons of `px` pixels.
Key key_of(const FileEntry& e, int px);

/// A cache bounded by the pixels it holds: the least recently used entries go first.
template <class V>
class PixelLru {
public:
    explicit PixelLru(std::uint64_t budget = kPixelBudget) : budget_(budget) {}

    /// The cached value (and marks it used), or null.
    V* get(const Key& key) {
        const auto it = index_.find(key);
        if (it == index_.end()) {
            return nullptr;
        }
        order_.splice(order_.end(), order_, it->second);
        return &it->second->value;
    }
    bool contains(const Key& key) const { return index_.count(key) != 0; }
    void put(const Key& key, V value, std::uint64_t pixels) {
        if (const auto it = index_.find(key); it != index_.end()) {
            pixels_ -= it->second->pixels;
            order_.erase(it->second);
            index_.erase(it);
        }
        order_.push_back({key, std::move(value), pixels});
        index_[key] = std::prev(order_.end());
        pixels_ += pixels;
        while (pixels_ > budget_ && !order_.empty()) {
            pixels_ -= order_.front().pixels;
            index_.erase(order_.front().key);
            order_.pop_front();
        }
    }
    std::size_t size() const { return order_.size(); }
    std::uint64_t pixels() const { return pixels_; }
    std::uint64_t budget() const { return budget_; }

private:
    struct Entry {
        Key key;
        V value;
        std::uint64_t pixels;
    };
    std::uint64_t budget_;
    std::uint64_t pixels_ = 0;
    std::list<Entry> order_;  // least recently used first
    std::unordered_map<Key, typename std::list<Entry>::iterator, KeyHash> index_;
};

/// One thumbnail somebody wants.
struct Wish {
    Key key;
};

/// The decoder threads. `want` replaces what one owner (a grid) wants; the threads take wishes in order, skipping
/// what runs or finished already, and a running decode nobody wants any more is stopped. Results wait for
/// `take_done()`; `notify` runs on a worker thread whenever there are new ones.
class Workers {
public:
    using Decoder = std::function<std::optional<Image>(const std::filesystem::path&, int load, std::stop_token)>;
    struct Done {
        Key key;
        std::optional<Image> image;
        /// The decode was stopped because nobody wanted it: neither a picture nor a failure.
        bool stopped = false;
    };

    /// `decoder` defaults to img::decode.
    explicit Workers(std::function<void()> notify, Decoder decoder = {}, int threads = 2);
    /// Stops the decodes and waits (at most 2 s: a stuck mount must not hold the app) for the threads.
    ~Workers();
    Workers(const Workers&) = delete;
    Workers& operator=(const Workers&) = delete;

    void want(const void* owner, std::vector<Wish> wishes);
    void forget(const void* owner) { want(owner, {}); }
    std::vector<Done> take_done();
    /// Wishes not started yet, and decodes running.
    std::size_t waiting() const;
    std::size_t running() const;
    /// Every decode that started: file and load size (a test hook for "only what is in view").
    std::vector<std::pair<std::filesystem::path, int>> started() const;

    struct State;

private:
    std::shared_ptr<State> state_;
    std::vector<std::thread> threads_;
};

}  // namespace fileem::img::thumbs
