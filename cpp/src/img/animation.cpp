#include "img/animation.h"

#include <QBuffer>
#include <QImageReader>
#include <utility>

#include "img/image.h"

namespace fileem::img {

namespace {

constexpr int kShortestMs = 20;  // a frame that says it takes less gets kUsualMs, as in web browsers
constexpr int kUsualMs = 100;

bool can_move(const QImageReader& reader) {
    const QByteArray format = reader.format();  // (told by the content; asked first: nothing else is opened)
    return format == "gif" || format == "webp";
}

}  // namespace

bool Animation::moves(const QByteArray& bytes) {
    QBuffer buffer;
    buffer.setData(bytes);
    buffer.open(QIODevice::ReadOnly);
    QImageReader reader(&buffer);
    const QSize size = can_move(reader) ? reader.size() : QSize();
    return size.isValid() && rgba_bytes(size.width(), size.height()) != 0 && reader.supportsAnimation() &&
           reader.imageCount() > 1;
}

Animation::Animation(QByteArray bytes, QSize shown) : bytes_(std::move(bytes)), shown_(shown) {}

Animation::~Animation() = default;

void Animation::rewind() {
    reader_.reset();
    buffer_ = std::make_unique<QBuffer>();
    buffer_->setData(bytes_);
    buffer_->open(QIODevice::ReadOnly);
    reader_ = std::make_unique<QImageReader>(buffer_.get());
    if (!can_move(*reader_)) {
        ended_ = true;
    }
}

std::vector<Animation::Frame> Animation::next(int most, const std::stop_token& stop) {
    std::vector<Frame> out;
    if (!started_) {
        started_ = true;
        rewind();
    }
    bool fresh = false;  // just started over: a picture that gives nothing then never will
    while (!ended_ && static_cast<int>(out.size()) < most && !stop.stop_requested()) {
        QImage image = reader_->canRead() ? reader_->read() : QImage();
        if (image.isNull()) {
            if (!counted_) {
                counted_ = true;
                again_ = reader_->loopCount();  // known once the file was read
            }
            if (fresh || again_ == 0) {
                ended_ = true;
                break;
            }
            again_ -= again_ > 0 ? 1 : 0;
            rewind();
            fresh = true;
            continue;
        }
        fresh = false;
        const int ms = reader_->nextImageDelay();
        if (image.size() != shown_) {
            image = image.scaled(shown_, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
        }
        out.push_back({image.convertToFormat(QImage::Format_ARGB32_Premultiplied), ms < kShortestMs ? kUsualMs : ms});
    }
    return out;
}

}  // namespace fileem::img
