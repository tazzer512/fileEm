#pragma once
// Plays a moving picture (img/animation): frames are decoded in jobs, a few ahead, and given one by one when their time has
// come. It waits while nobody sees it.
#include <QByteArray>
#include <QImage>
#include <QObject>
#include <QSize>
#include <QTimer>
#include <deque>
#include <functional>
#include <memory>

#include "core/jobs.h"
#include "img/animation.h"

namespace fileem::ui {

class MovingPicture final : public QObject {
    Q_OBJECT

public:
    /// `seen`: whether the picture can be seen now.
    MovingPicture(std::function<bool()> seen, QObject* parent);
    ~MovingPicture() override;

    void start(Jobs& jobs, const QByteArray& bytes, QSize shown);
    void stop();
    bool active() const { return animation_ != nullptr; }
    void set_paused(bool paused);
    bool paused() const { return paused_; }

signals:
    void frame(const QImage& image);

private:
    void show_next();
    void decode_more();

    std::function<bool()> seen_;
    Jobs* jobs_ = nullptr;
    std::shared_ptr<img::Animation> animation_;  // used by the job under way only
    JobHandle job_;
    std::deque<img::Animation::Frame> ahead_;
    QTimer timer_;
    int most_ = 1;           // frames decoded at a time
    bool decoding_ = false;
    bool ended_ = false;     // no more frames to decode
    bool waiting_ = false;   // the next frame's time has come, but it isn't decoded yet
    bool paused_ = false;
};

}  // namespace fileem::ui
