#pragma once
// The music visualiser: bars, a wave for every channel, coloured levels or the demo scene (ui/visuals, ui/demo_scene),
// each in three colour schemes: a click goes to the next one.
// It animates only while it is shown and something moves: samples coming in, or bars still falling. Hidden (the
// visualiser off, the preview closed), it analyses and draws nothing.

#include <QElapsedTimer>
#include <QTimer>
#include <QWidget>
#include <array>
#include <memory>
#include <span>
#include <vector>

#include "core/spectrum.h"
#include "ui/visuals.h"

namespace fileem::ui {

class DemoScene;

class SpectrumView : public QWidget {
    Q_OBJECT

public:
    explicit SpectrumView(QWidget* parent = nullptr);
    ~SpectrumView() override;

    /// What it shows (Visual::Off: nothing; its owner hides it).
    void set_visual(Visual v);
    Visual visual() const { return visual_; }
    /// The colour scheme of `v`, 0 to visuals::COLOURS - 1.
    void set_colours(Visual v, int colours);
    int colours(Visual v) const { return colours_[static_cast<std::size_t>(v)]; }
    /// What the demo scene's text says.
    void set_title(const QString& title) { title_ = title; }

    /// The channels of what plays, heard now; without them the waves are the speakers' (from push).
    void set_waves(std::vector<visuals::Wave> waves);
    /// The waves shown (for tests).
    std::vector<visuals::Wave> waves() const;

    /// Samples that just played (see spectrum::Analyzer::push); ignored while hidden.
    void push(std::span<const float> interleaved, int channels, int rate);
    /// The music stopped or paused: the bars fall back.
    void silence();
    /// Another file: the bars are down at once.
    void clear();

signals:
    /// A click chose another colour scheme for the visual shown.
    void colours_changed();

public:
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
    void mousePressEvent(QMouseEvent* event) override;

private:
    void wake();
    void step(double seconds);

    void keep_speakers(std::span<const float> interleaved, int channels, int rate);
    void forget_waves();

    spectrum::Analyzer analyzer_;
    Visual visual_ = Visual::Bars;
    std::array<int, VISUALS> colours_{};
    QString title_;
    std::vector<visuals::Wave> waves_;           // given by set_waves
    std::vector<std::vector<float>> speakers_;   // the newest samples of each speaker, thinned out
    std::size_t thin_ = 0;                       // frames since the last one kept
    std::unique_ptr<DemoScene> demo_;            // made when it is first shown
    QTimer timer_;
    QElapsedTimer clock_;
};

}  // namespace fileem::ui
