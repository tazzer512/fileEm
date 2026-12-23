#include "ui/moving_picture.h"

#include <algorithm>
#include <utility>

namespace fileem::ui {

namespace {

constexpr qint64 kAheadBytes = 48ll * 1024 * 1024;
constexpr int kLookAgainMs = 250;  // while it can't be seen

}  // namespace

MovingPicture::MovingPicture(std::function<bool()> seen, QObject* parent) : QObject(parent), seen_(std::move(seen)) {
    timer_.setSingleShot(true);
    timer_.setTimerType(Qt::PreciseTimer);
    connect(&timer_, &QTimer::timeout, this, &MovingPicture::show_next);
}

MovingPicture::~MovingPicture() {
    stop();
}

void MovingPicture::start(Jobs& jobs, const QByteArray& bytes, QSize shown) {
    stop();
    jobs_ = &jobs;
    animation_ = std::make_shared<img::Animation>(bytes, shown);
    const qint64 frame_bytes = std::max<qint64>(1, 4ll * shown.width() * shown.height());
    most_ = static_cast<int>(std::clamp<qint64>(kAheadBytes / 2 / frame_bytes, 1, 12));
    waiting_ = true;
    decode_more();
}

void MovingPicture::stop() {
    timer_.stop();
    job_.cancel();
    job_ = JobHandle();
    animation_.reset();
    ahead_.clear();
    decoding_ = ended_ = waiting_ = paused_ = false;
}

void MovingPicture::set_paused(bool paused) {
    if (!active() || paused_ == paused) {
        return;
    }
    paused_ = paused;
    if (paused) {
        timer_.stop();
    } else {
        show_next();
    }
}

void MovingPicture::decode_more() {
    if (decoding_ || ended_ || !active() || static_cast<int>(ahead_.size()) > most_ / 2) {
        return;
    }
    decoding_ = true;
    job_ = jobs_->io([animation = animation_, most = most_](std::stop_token stop) { return animation->next(most, stop); },
                     [this](std::vector<img::Animation::Frame> frames) {
                         decoding_ = false;
                         ended_ = static_cast<int>(frames.size()) < most_;
                         std::move(frames.begin(), frames.end(), std::back_inserter(ahead_));
                         if (waiting_ && !paused_) {
                             show_next();
                         }
                     },
                     [this](const std::string&) {
                         decoding_ = false;
                         ended_ = true;  // the frames shown so far stay
                     });
}

void MovingPicture::show_next() {
    if (!active() || paused_) {
        return;
    }
    if (!seen_()) {
        timer_.start(kLookAgainMs);
        return;
    }
    waiting_ = ahead_.empty();
    if (!waiting_) {
        const img::Animation::Frame next = std::move(ahead_.front());
        ahead_.pop_front();
        timer_.start(next.ms);
        emit frame(next.image);
    }
    decode_more();
}

}  // namespace fileem::ui
