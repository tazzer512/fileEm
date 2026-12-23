#pragma once
// The visualiser's demo scene, after the Amiga's music demos: copper bars, stars, a turning cube, ProTracker's level bars,
// a scrolling text in a wave and a dancer who moves to the music. Drawn small and enlarged, so it has the coarse pixels of
// its time and costs the same in a big window. It moves only by step(): no music, no motion.

#include <QImage>
#include <QPainter>
#include <QRect>
#include <QString>
#include <array>
#include <span>
#include <vector>

namespace fileem::ui {

class DemoScene {
public:
    DemoScene();

    /// `seconds` later, with the music's levels (0 to 1, low to high): the beat comes from the low ones.
    void step(double seconds, std::span<const float> levels);
    void paint(QPainter& p, const QRect& area, const QString& title, int colours);

    /// How far the dance has gone (a step a beat), and the beat's flash (1 at the beat, then fading). For tests.
    double dance() const { return dance_; }
    double beat() const { return beat_; }

private:
    void draw(QPainter& p, int width, const QString& title, int colours);
    void draw_dancer(QPainter& p, double x, double floor, double height, const QColor& body, const QColor& edge) const;
    void draw_cube(QPainter& p, double x, double y, double size, const QColor& colour) const;
    void draw_text(QPainter& p, int width, const QString& text, const QColor& top, const QColor& bottom) const;

    struct Star {
        double x = 0;  // 0..1
        double y = 0;
        double speed = 0;
    };
    std::array<Star, 60> stars_;
    std::vector<float> levels_;
    double time_ = 0;
    double dance_ = 0;
    double beat_ = 0;
    double bass_ = 0;         // the low levels now...
    double usual_bass_ = 0;   // ...and lately
    double since_beat_ = 0;   // seconds
    double beat_length_ = 0.5;
    QImage canvas_;
};

}  // namespace fileem::ui
