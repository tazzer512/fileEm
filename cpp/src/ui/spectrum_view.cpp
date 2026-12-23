#include "ui/spectrum_view.h"

#include <QMouseEvent>
#include <QPainter>
#include <algorithm>
#include <utility>

#include "ui/demo_scene.h"

namespace fileem::ui {

namespace {

constexpr int kFrameMs = 33;  // about 30 frames a second
constexpr std::size_t kWaveSamples = 1024;  // kept for each speaker...
constexpr int kWaveRate = 12000;            // ...at about this rate: 85 ms, half of which shows
constexpr int kMostSpeakers = 8;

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

SpectrumView::~SpectrumView() = default;

void SpectrumView::set_visual(Visual v) {
    visual_ = v;
    if (v == Visual::Demo && demo_ == nullptr) {
        demo_ = std::make_unique<DemoScene>();
    }
    setCursor(v == Visual::Off ? Qt::ArrowCursor : Qt::PointingHandCursor);
    setToolTip(visual_name(v) + QStringLiteral(". Click for other colours"));
    update();
}

void SpectrumView::set_colours(Visual v, int colours) {
    colours_[static_cast<std::size_t>(v)] = std::clamp(colours, 0, visuals::COLOURS - 1);
    update();
}

void SpectrumView::mousePressEvent(QMouseEvent* event) {
    if (event->button() != Qt::LeftButton || visual_ == Visual::Off) {
        QWidget::mousePressEvent(event);
        return;
    }
    set_colours(visual_, (colours(visual_) + 1) % visuals::COLOURS);
    emit colours_changed();
}

void SpectrumView::set_waves(std::vector<visuals::Wave> waves) {
    waves_ = std::move(waves);
}

std::vector<visuals::Wave> SpectrumView::waves() const {
    if (!waves_.empty()) {
        return waves_;
    }
    std::vector<visuals::Wave> out;
    for (std::size_t i = 0; i < speakers_.size(); ++i) {
        const QString name = speakers_.size() == 1   ? QStringLiteral("Mono")
                             : speakers_.size() == 2 ? (i == 0 ? QStringLiteral("Left") : QStringLiteral("Right"))
                                                     : QStringLiteral("Channel %1").arg(i + 1);
        out.push_back({name, speakers_[i]});
    }
    return out;
}

void SpectrumView::keep_speakers(std::span<const float> interleaved, int channels, int rate) {
    if (channels < 1 || rate < 1) {
        return;
    }
    const auto every = static_cast<std::size_t>(channels);
    const auto kept = static_cast<std::size_t>(std::min(channels, kMostSpeakers));
    if (speakers_.size() != kept) {
        speakers_.assign(kept, {});
    }
    const auto step = static_cast<std::size_t>(std::max(1, rate / kWaveRate));
    for (std::size_t f = 0; f + every <= interleaved.size(); f += every) {
        if (++thin_ < step) {
            continue;
        }
        thin_ = 0;
        for (std::size_t c = 0; c < kept; ++c) {
            speakers_[c].push_back(interleaved[f + c]);
        }
    }
    for (auto& s : speakers_) {
        if (s.size() > kWaveSamples) {
            s.erase(s.begin(), s.end() - static_cast<std::ptrdiff_t>(kWaveSamples));
        }
    }
}

void SpectrumView::forget_waves() {
    waves_.clear();
    speakers_.clear();
}

void SpectrumView::push(std::span<const float> interleaved, int channels, int rate) {
    if (!isVisible()) {
        return;  // off: nothing is analysed
    }
    analyzer_.push(interleaved, channels, rate);
    if (visual_ == Visual::Waves) {
        keep_speakers(interleaved, channels, rate);
    }
    wake();
}

void SpectrumView::silence() {
    analyzer_.silence();
    forget_waves();
    wake();  // the bars fall back, then the timer stops
}

void SpectrumView::clear() {
    analyzer_.clear();
    forget_waves();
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
    if (visual_ == Visual::Demo && demo_ != nullptr) {
        demo_->step(seconds, analyzer_.levels());
    }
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
    const QRectF area = QRectF(rect()).adjusted(8, 6, -8, -6);
    switch (visual_) {
        case Visual::Bars:
            visuals::paint_bars(p, area, analyzer_, palette(), colours(visual_));
            break;
        case Visual::Waves:
            visuals::paint_waves(p, area, waves(), colours(visual_));
            break;
        case Visual::Levels:
            visuals::paint_levels(p, area, analyzer_, colours(visual_));
            break;
        case Visual::Demo:
            demo_->paint(p, area.toRect(), title_, colours(visual_));
            break;
        case Visual::Off:
            break;
    }
}

}  // namespace fileem::ui
