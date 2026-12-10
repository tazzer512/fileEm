#include "ui/spectrum_view.h"

#include <QPainter>
#include <algorithm>
#include <cmath>

namespace fileem::ui {

namespace {

constexpr int kFrameMs = 33;  // about 30 frames a second

}  // namespace

SpectrumView::SpectrumView(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("preview-audio-spectrum"));
    setAccessibleName(QStringLiteral("Visualiser"));
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    timer_.setInterval(kFrameMs);
    connect(&timer_, &QTimer::timeout, this, [this] {
        const qint64 ms = clock_.isValid() ? clock_.restart() : kFrameMs;
        step(static_cast<double>(ms) / 1000.0);
    });
}

void SpectrumView::push(std::span<const float> interleaved, int channels, int rate) {
    if (!isVisible()) {
        return;  // off: nothing is analysed
    }
    analyzer_.push(interleaved, channels, rate);
    wake();
}

void SpectrumView::silence() {
    analyzer_.silence();
    wake();  // the bars fall back, then the timer stops
}

void SpectrumView::clear() {
    analyzer_.clear();
    timer_.stop();
    update();
}

void SpectrumView::step_for_tests(double seconds) {
    step(seconds);
}

void SpectrumView::wake() {
    if (isVisible() && !timer_.isActive() && !analyzer_.settled()) {
        clock_.start();
        timer_.start();
    }
}

void SpectrumView::step(double seconds) {
    analyzer_.update(seconds);
    update();
    if (analyzer_.settled()) {
        timer_.stop();
    }
}

void SpectrumView::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    wake();
}

void SpectrumView::hideEvent(QHideEvent* event) {
    timer_.stop();
    analyzer_.clear();  // shown again, it starts from nothing rather than from an old picture
    QWidget::hideEvent(event);
}

void SpectrumView::paintEvent(QPaintEvent*) {
    QPainter p(this);
    const auto& levels = analyzer_.levels();
    const auto& peaks = analyzer_.peaks();
    const int n = static_cast<int>(levels.size());
    const QRectF area = QRectF(rect()).adjusted(8, 6, -8, -6);
    if (n == 0 || area.width() < n || area.height() < 4) {
        return;
    }
    const double gap = area.width() / n >= 6 ? 2.0 : 0.0;
    const double bar = (area.width() - gap * (n - 1)) / n;
    const double cap = std::max(2.0, area.height() / 60);
    QColor base = palette().color(QPalette::Highlight);
    QColor faint = base;
    faint.setAlphaF(0.12F);
    QColor peak_colour = palette().color(QPalette::WindowText);
    peak_colour.setAlphaF(0.7F);
    for (int i = 0; i < n; ++i) {
        const double x = area.left() + i * (bar + gap);
        p.fillRect(QRectF(x, area.top(), bar, area.height()), faint);  // the empty bar, so the layout always shows
        const double h = std::clamp(static_cast<double>(levels[static_cast<std::size_t>(i)]), 0.0, 1.0) * area.height();
        if (h > 0.5) {
            p.fillRect(QRectF(x, area.bottom() - h, bar, h), base);
        }
        const double ph = std::clamp(static_cast<double>(peaks[static_cast<std::size_t>(i)]), 0.0, 1.0) * area.height();
        if (ph > 0.5) {
            p.fillRect(QRectF(x, std::max(area.top(), area.bottom() - ph - cap), bar, cap), peak_colour);
        }
    }
}

}  // namespace fileem::ui
