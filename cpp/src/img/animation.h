#pragma once
// A moving picture (GIF, WebP), decoded a few frames at a time so a long one never fills the memory. Used by one thread at a
// time (ui/moving_picture asks for frames in jobs). It starts over at its end as often as the file says.
#include <QByteArray>
#include <QImage>
#include <QSize>
#include <memory>
#include <stop_token>
#include <vector>

class QBuffer;
class QImageReader;

namespace fileem::img {

class Animation {
public:
    struct Frame {
        QImage image;
        int ms = 100;  // how long it shows
    };

    /// Whether the bytes are a picture with more than one frame.
    static bool moves(const QByteArray& bytes);

    /// `shown`: the size the frames are given in.
    Animation(QByteArray bytes, QSize shown);
    ~Animation();
    Animation(const Animation&) = delete;
    Animation& operator=(const Animation&) = delete;

    /// The next frames, at most `most`; fewer when it ends for good or is stopped.
    std::vector<Frame> next(int most, const std::stop_token& stop = {});

private:
    void rewind();

    QByteArray bytes_;
    QSize shown_;
    std::unique_ptr<QBuffer> buffer_;
    std::unique_ptr<QImageReader> reader_;
    int again_ = 0;  // how often it starts over; -1: always
    bool counted_ = false;  // again_ is known
    bool started_ = false;
    bool ended_ = false;
};

}  // namespace fileem::img
