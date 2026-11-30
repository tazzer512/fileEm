#pragma once
// The image thumbnails of the icon views (port of Thumbnails, the Qt half): the decoder threads and the
// pixel-bounded LRU are img/thumbs; here the results become QImages and the views are told. A grid says what it
// shows right now (`want`), looks the pictures up while it paints (`find`), and gets `ready` when new ones
// arrived. A cached picture belongs to a file version and load size, so a view never shows another file's.

#include <QImage>
#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <unordered_set>
#include <vector>

#include "core/dispatcher.h"
#include "core/file_entry.h"
#include "img/thumbs.h"

namespace fileem::ui {

class Thumbnails {
public:
    explicit Thumbnails(Dispatcher& dispatcher);
    ~Thumbnails();
    Thumbnails(const Thumbnails&) = delete;
    Thumbnails& operator=(const Thumbnails&) = delete;

    /// The thumbnail for icons of `px` pixels, when it is loaded (and marks it used).
    const QImage* find(const FileEntry& e, int px);
    /// Replaces what `owner` shows: the first entries first. The ones that have no thumbnail yet and can have
    /// one are decoded (at `load_size(px)`), everything an owner no longer shows is dropped from the queue.
    /// `ready` runs on the UI thread when pictures arrived (once per batch).
    void want(const void* owner, const std::vector<FileEntry>& entries, int px, std::function<void()> ready);
    void forget(const void* owner);

    /// Whether this file (in this version) has no usable picture: it is not tried again until it changes.
    bool failed(const FileEntry& e, int px) const;
    std::size_t cached() const { return cache_.size(); }
    /// How many files without a picture are remembered at most (then the list starts again).
    static constexpr std::size_t kFailedLimit = 20000;
    std::size_t failed_count() const { return failed_.size(); }
    void set_failed_limit_for_tests(std::size_t limit) { failed_limit_ = limit; }
    /// Test hooks: every decode that started (file and load size), the queue, and an injected decoder.
    std::vector<std::pair<std::filesystem::path, int>> decodes() const { return workers_->started(); }
    std::size_t waiting() const { return workers_->waiting(); }
    std::size_t running() const { return workers_->running(); }
    /// Replaces the decoder threads (tests: a decoder they can hold). Drops everything cached.
    void set_decoder(img::thumbs::Workers::Decoder decoder);

private:
    void start_workers(img::thumbs::Workers::Decoder decoder);
    void collect();

    Dispatcher& dispatcher_;
    std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
    std::shared_ptr<std::atomic<bool>> pending_ = std::make_shared<std::atomic<bool>>(false);
    img::thumbs::PixelLru<QImage> cache_;
    std::unordered_set<img::thumbs::Key, img::thumbs::KeyHash> failed_;
    std::size_t failed_limit_ = kFailedLimit;
    std::map<const void*, std::function<void()>> owners_;
    std::unique_ptr<img::thumbs::Workers> workers_;
};

}  // namespace fileem::ui
