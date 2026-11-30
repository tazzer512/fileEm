#include "ui/thumbnails.h"

#include "img/qt_decoder.h"

namespace fileem::ui {

namespace {

QImage to_qimage(const img::Image& image) {
    if (image.width <= 0 || image.height <= 0 ||
        image.rgba.size() < static_cast<std::size_t>(image.width) * static_cast<std::size_t>(image.height) * 4) {
        return {};
    }
    // premultiplied once here: painting a straight-alpha image converts it on every paint (Qt's slow path)
    return QImage(image.rgba.data(), image.width, image.height, image.width * 4, QImage::Format_RGBA8888)
        .convertToFormat(QImage::Format_ARGB32_Premultiplied);
}

}  // namespace

Thumbnails::Thumbnails(Dispatcher& dispatcher) : dispatcher_(dispatcher) {
    if (!img::common_decoder()) {
        img::install_qt_decoder();  // PNG, JPEG, GIF and BMP through Qt's image readers
    }
    start_workers({});
}

Thumbnails::~Thumbnails() {
    *alive_ = false;  // posted collects that have not run yet do nothing
    workers_.reset();
}

void Thumbnails::start_workers(img::thumbs::Workers::Decoder decoder) {
    Dispatcher* dispatcher = &dispatcher_;
    const auto alive = alive_;
    const auto pending = pending_;
    // runs on a decoder thread: one collect is queued at a time, whatever the number of results
    workers_ = std::make_unique<img::thumbs::Workers>(
        [this, dispatcher, alive, pending] {
            if (!pending->exchange(true)) {
                dispatcher->post([this, alive, pending] {
                    pending->store(false);
                    if (*alive) {
                        collect();
                    }
                });
            }
        },
        std::move(decoder));
}

void Thumbnails::set_decoder(img::thumbs::Workers::Decoder decoder) {
    owners_.clear();
    cache_ = img::thumbs::PixelLru<QImage>();
    failed_.clear();
    start_workers(std::move(decoder));
}

const QImage* Thumbnails::find(const FileEntry& e, int px) {
    return cache_.get(img::thumbs::key_of(e, px));
}

bool Thumbnails::failed(const FileEntry& e, int px) const {
    return failed_.count(img::thumbs::key_of(e, px)) != 0;
}

void Thumbnails::want(const void* owner, const std::vector<FileEntry>& entries, int px, std::function<void()> ready) {
    owners_[owner] = std::move(ready);
    std::vector<img::thumbs::Wish> wishes;
    for (const FileEntry& e : entries) {
        if (!img::thumbs::supports(e)) {
            continue;
        }
        const img::thumbs::Key key = img::thumbs::key_of(e, px);
        if (!cache_.contains(key) && failed_.count(key) == 0) {
            wishes.push_back({key});
        }
    }
    workers_->want(owner, std::move(wishes));
}

void Thumbnails::forget(const void* owner) {
    owners_.erase(owner);
    workers_->forget(owner);
}

void Thumbnails::collect() {
    bool any = false;
    bool stopped = false;
    for (img::thumbs::Workers::Done& d : workers_->take_done()) {
        if (d.image) {
            QImage picture = to_qimage(*d.image);
            if (!picture.isNull()) {
                const auto pixels = static_cast<std::uint64_t>(picture.width()) * static_cast<std::uint64_t>(picture.height());
                cache_.put(d.key, std::move(picture), pixels);
                failed_.erase(d.key);
                any = true;
                continue;
            }
        }
        if (d.stopped) {
            stopped = true;  // nobody wanted it when it was stopped: the views ask again if they still do
        } else {
            if (failed_.size() >= failed_limit_) {
                failed_.clear();  // bounded: the files forgotten here are tried once more when they show again
            }
            failed_.insert(d.key);  // no picture in this version of the file: not asked again until it changes
        }
    }
    if (!any && !stopped) {
        return;
    }
    std::vector<std::function<void()>> callbacks;
    for (const auto& [owner, ready] : owners_) {
        static_cast<void>(owner);
        if (ready) {
            callbacks.push_back(ready);
        }
    }
    for (const auto& cb : callbacks) {
        cb();
    }
}

}  // namespace fileem::ui
