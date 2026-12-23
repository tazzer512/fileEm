#pragma once
// The visualiser's demo scene, after the Amiga's dance demos of 1992: a dancer as a flat silhouette with coloured
// after-images, in shots that change every eight beats and fade into each other, with wireframes flying behind her. Drawn
// small and enlarged, so it looks a little coarse as in its time and costs the same in a big window. It moves only by
// step(): no music, no motion.

#include <QColor>
#include <QImage>
#include <QPainter>
#include <QRect>
#include <QString>
#include <cstdint>
#include <span>

#include "ui/wireframes.h"

namespace fileem::ui {

class DemoScene {
public:
    /// The wireframes are drawn by lot: others every time, or the same ones for the same `seed` (tests).
    DemoScene();
    explicit DemoScene(std::uint32_t seed) : wireframes_(seed) {}

    /// `seconds` later, with the music's levels (0 to 1, low to high): the beat comes from the low ones.
    void step(double seconds, std::span<const float> levels);
    void paint(QPainter& p, const QRect& area, const QString& title, int colours);

    /// How far the dance has gone (a step a beat), and the beat's flash (1 at the beat, then fading). For tests.
    double dance() const { return dance_; }
    double beat() const { return beat_; }
    const Wireframes& wireframes() const { return wireframes_; }

    static constexpr int SHOTS = 5;
    static constexpr int SHOT_BEATS = 8;
    /// The shot that shows now.
    int shot() const { return static_cast<int>(dance_ / SHOT_BEATS) % SHOTS; }

private:
    void draw(QPainter& p, int width, const QString& title, int colours);
    /// The dancer as she was at `dance`, `height` high, standing at (x, floor).
    void draw_figure(QPainter& p, double dance, double x, double floor, double height, const QColor& colour,
                     bool mirrored = false) const;
    /// The same, filled with a pattern and torn into teeth.
    void draw_torn(QPainter& p, double x, double floor, double height, const QColor& light, const QColor& dark);

    double time_ = 0;
    double dance_ = 0;
    double beat_ = 0;
    double bass_ = 0;        // the low levels now...
    double usual_bass_ = 0;  // ...and lately
    double since_beat_ = 0;  // seconds
    double beat_length_ = 0.5;
    Wireframes wireframes_;
    QImage canvas_;
    QImage layer_;
};

}  // namespace fileem::ui
