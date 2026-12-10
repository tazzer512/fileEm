#pragma once
// The music visualiser's bars (C++ only): draws spectrum::Analyzer's levels and peak caps in the palette's colours.
// It animates only while it is shown and something moves: samples coming in, or bars still falling. Hidden (the
// visualiser off, the preview closed), it analyses and draws nothing.

#include <QElapsedTimer>
#include <QTimer>
#include <QWidget>
#include <span>

#include "core/spectrum.h"

namespace fileem::ui {

class SpectrumView : public QWidget {
    Q_OBJECT

public:
    explicit SpectrumView(QWidget* parent = nullptr);

    /// Samples that just played (see spectrum::Analyzer::push); ignored while hidden.
    void push(std::span<const float> interleaved, int channels, int rate);
    /// The music stopped or paused: the bars fall back.
    void silence();
    /// Another file: the bars are down at once.
    void clear();

    /// Whether its timer runs (for tests: nothing runs while hidden or settled).
    bool animating() const { return timer_.isActive(); }
    const spectrum::Analyzer& analyzer() const { return analyzer_; }
    /// One animation step of `seconds`, as the timer would (tests).
    void step_for_tests(double seconds);

    QSize sizeHint() const override { return {240, 120}; }
    QSize minimumSizeHint() const override { return {60, 40}; }

protected:
    void paintEvent(QPaintEvent* event) override;
    void showEvent(QShowEvent* event) override;
    void hideEvent(QHideEvent* event) override;

private:
    void wake();
    void step(double seconds);

    spectrum::Analyzer analyzer_;
    QTimer timer_;
    QElapsedTimer clock_;
};

}  // namespace fileem::ui
