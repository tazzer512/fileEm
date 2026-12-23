#pragma once
// The preview's picture.
#include <QImage>
#include <QPaintEvent>
#include <QPainter>
#include <QWidget>
#include <algorithm>
#include <cmath>

namespace fileem::ui {

/// Draws the picture at the pane's zoom: the widget has the picture's shown size and paints only what is exposed
/// (a picture at zoom 32 would be a pixmap of gigabytes). Shrinking uses a smooth, cached copy.
class ImageCanvas : public QWidget {
public:
    explicit ImageCanvas(QWidget* parent = nullptr) : QWidget(parent) {
        setObjectName(QStringLiteral("preview-canvas"));
        setCursor(Qt::OpenHandCursor);
        setAttribute(Qt::WA_OpaquePaintEvent, false);
    }

    void set_image(const QImage& image) {
        image_ = image;
        reduced_ = QImage();
        update();
    }

    void set_zoom(double zoom, bool fitting) {
        // fitting rounds down: a canvas a pixel bigger than its viewport would raise a scroll bar and shrink the viewport
        const auto side = [&](int n) {
            const double v = n * zoom;
            return std::max(1, static_cast<int>(fitting ? std::floor(v + 1e-6) : std::lround(v)));
        };
        zoom_ = zoom;
        if (!image_.isNull()) {
            setFixedSize(side(image_.width()), side(image_.height()));
        }
        update();
    }

protected:
    void paintEvent(QPaintEvent* event) override {
        if (image_.isNull()) {
            return;
        }
        QPainter p(this);
        const QRect exposed = event->rect();
        if (zoom_ < 1 && width() < image_.width()) {
            if (reduced_.size() != size()) {
                reduced_ = image_.scaled(size(), Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
            }
            p.drawImage(exposed, reduced_, exposed);
            return;
        }
        const double sx = static_cast<double>(width()) / image_.width();
        const double sy = static_cast<double>(height()) / image_.height();
        p.setRenderHint(QPainter::SmoothPixmapTransform, zoom_ < 4);
        const QRectF source(exposed.x() / sx, exposed.y() / sy, exposed.width() / sx, exposed.height() / sy);
        p.drawImage(QRectF(exposed), image_, source);
    }

private:
    QImage image_;
    QImage reduced_;
    double zoom_ = 1;
};

}  // namespace fileem::ui
