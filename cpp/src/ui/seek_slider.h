#pragma once
// The position slider of the music and video players: a press anywhere on it takes the handle there (Qt's own goes a page
// towards it), and the drag goes on from that place.
#include <QMouseEvent>
#include <QSlider>
#include <QStyle>
#include <QStyleOptionSlider>

namespace fileem::ui {

class SeekSlider final : public QSlider {
public:
    using QSlider::QSlider;

protected:
    void mousePressEvent(QMouseEvent* event) override {
        if (event->button() == Qt::LeftButton && orientation() == Qt::Horizontal && maximum() > minimum()) {
            QStyleOptionSlider option;
            initStyleOption(&option);
            const QRect handle = style()->subControlRect(QStyle::CC_Slider, &option, QStyle::SC_SliderHandle, this);
            const int x = event->position().toPoint().x();
            if (x < handle.left() || x > handle.right()) {
                const QRect groove = style()->subControlRect(QStyle::CC_Slider, &option, QStyle::SC_SliderGroove, this);
                const int there = QStyle::sliderValueFromPosition(minimum(), maximum(), x - groove.left() - handle.width() / 2,
                                                                  groove.width() - handle.width(), option.upsideDown);
                setSliderPosition(there);
                emit sliderMoved(there);
            }
        }
        QSlider::mousePressEvent(event);  // on the handle by now: it is taken from here
    }
};

}  // namespace fileem::ui
