#include "ui/demo_scene.h"

#include <QFont>
#include <QFontMetrics>
#include <QLinearGradient>
#include <QTransform>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <random>

#include "ui/dancer.h"
#include "ui/visuals.h"

namespace fileem::ui {

namespace {

constexpr int kHeight = 240;  // the scene's own measure...
constexpr int kFine = 2;       // ...and its pixels in one of those
constexpr double kPi = 3.14159265358979323846;

struct Scheme {
    QRgb pale, bright, deep, hot, cool, ink;
};
constexpr std::array<Scheme, visuals::COLOURS> kSchemes{{
    {0xffd6d9d6, 0xffc6e01c, 0xff1a1048, 0xffff3c8c, 0xff28b4e6, 0xff141218},  // lime and night blue
    {0xffdfe4f4, 0xff2c9cff, 0xff34082e, 0xffffae1e, 0xffe83a5a, 0xff0c0e1a},  // sky and amber
    {0xfff6e4d4, 0xffff6428, 0xff06302e, 0xff28dcb4, 0xffffd23c, 0xff180e0a},  // orange and sea green
}};

double mix(double a, double b, double t) {
    return a + (b - a) * t;
}

QColor blend(const QColor& a, const QColor& b, double t) {
    t = std::clamp(t, 0.0, 1.0);
    return QColor(static_cast<int>(mix(a.red(), b.red(), t)), static_cast<int>(mix(a.green(), b.green(), t)),
                  static_cast<int>(mix(a.blue(), b.blue(), t)));
}

}  // namespace

DemoScene::DemoScene() : DemoScene(std::random_device{}()) {}

void DemoScene::step(double seconds, std::span<const float> levels) {
    seconds = std::clamp(seconds, 0.0, 0.25);
    time_ += seconds;
    since_beat_ += seconds;
    // a beat: the bass well above what it was lately
    const std::size_t low = std::max<std::size_t>(1, levels.size() / 5);
    double bass = 0;
    for (std::size_t i = 0; i < low && i < levels.size(); ++i) {
        bass += static_cast<double>(levels[i]);
    }
    bass /= static_cast<double>(low);
    const bool rises = bass > bass_ + 0.04 && bass > usual_bass_ * 1.12;
    bass_ = bass;
    usual_bass_ += (bass - usual_bass_) * std::min(1.0, seconds * 1.5);
    beat_ = std::max(0.0, beat_ - seconds * 3);
    if ((rises && since_beat_ > 0.28) || since_beat_ > 1.0) {
        beat_length_ = std::clamp(mix(beat_length_, since_beat_, 0.4), 0.3, 1.0);
        since_beat_ = 0;
        beat_ = 1;
        wireframes_.kick();
    }
    const int before = shot();
    dance_ += seconds / beat_length_;
    if (shot() != before) {
        wireframes_.deal();  // every shot has its own, changed while the picture is covered
    }
    wireframes_.step(seconds, beat_);
}

void DemoScene::paint(QPainter& p, const QRect& area, const QString& title, int colours) {
    if (area.width() < 16 || area.height() < 16) {
        return;
    }
    const int width = std::clamp(area.width() * kHeight / area.height(), 80, 640);
    if (canvas_.width() != width * kFine) {
        canvas_ = QImage(width * kFine, kHeight * kFine, QImage::Format_RGB32);
    }
    {
        QPainter small(&canvas_);
        small.scale(kFine, kFine);
        draw(small, width, title, colours);
    }
    p.setRenderHint(QPainter::SmoothPixmapTransform, false);
    p.drawImage(area, canvas_);
}

void DemoScene::draw(QPainter& p, int width, const QString& title, int colours) {
    const Scheme& c = kSchemes.at(static_cast<std::size_t>(std::clamp(colours, 0, visuals::COLOURS - 1)));
    const QColor pale(c.pale), bright(c.bright), deep(c.deep), hot(c.hot), cool(c.cool), ink(c.ink);
    const double into = std::fmod(dance_, SHOT_BEATS) / SHOT_BEATS;  // the shot, 0 to 1
    const double middle = width / 2.0;
    const QRect all(0, 0, width, kHeight);
    QColor word = ink;
    p.setRenderHint(QPainter::Antialiasing, false);
    p.setPen(Qt::NoPen);
    const auto wires = [&](const QColor& a, const QColor& b, const QColor& other) {
        wireframes_.paint(p, QSizeF(width, kHeight), beat_, {a, b, other});
    };
    switch (shot()) {
        case 0: {  // close by, before a light that wanders
            const double turn = time_ * 0.4;
            const QPointF centre(middle, kHeight / 2.0);
            const QPointF way(std::cos(turn) * width * 0.55, std::sin(turn) * kHeight * 0.6);
            QLinearGradient light(centre - way, centre + way);
            light.setColorAt(0, pale);
            light.setColorAt(0.35, blend(pale, bright, 0.15));
            light.setColorAt(1, blend(bright, pale, 0.3 * beat_));
            p.fillRect(all, light);
            wires(hot, deep, cool);
            const double height = mix(300, 345, into);
            const double floor = 18 + height;
            draw_figure(p, dance_ - 0.7, middle, floor, height, blend(bright, pale, 0.45));
            draw_figure(p, dance_ - 0.35, middle, floor, height, bright);
            draw_figure(p, dance_, middle, floor, height, ink);
            break;
        }
        case 1: {  // torn into teeth
            p.fillRect(all, deep.lighter(100 + static_cast<int>(35 * beat_)));
            word = pale;
            wires(bright, hot, cool);
            draw_torn(p, middle, 226, 208, pale, blend(pale, deep, 0.55));
            break;
        }
        case 2: {  // rings that run outwards
            const double run = dance_ * 0.5 - std::floor(dance_ * 0.5);
            p.fillRect(all, hot);
            const double reach = std::hypot(middle, kHeight / 2.0) + 60;
            const auto rings = static_cast<int>(reach / 30) + 2;
            for (int i = rings; i >= 0; --i) {
                const double r = (i + run * 2) * 30;
                const bool odd = i % 2 != 0;
                p.setBrush(odd ? hot : blend(hot, bright, 0.75 + 0.25 * beat_));
                p.drawEllipse(QPointF(middle, 112), r, r);
            }
            wires(ink, pale, deep);
            draw_figure(p, dance_ - 0.4, middle, 230, 214, pale);
            draw_figure(p, dance_, middle, 230, 214, ink);
            break;
        }
        case 3: {  // a long trail, every after-image another colour
            p.fillRect(all, ink);
            word = pale;
            wires(bright, cool, hot);
            constexpr int kTrail = 7;
            const std::array<QColor, 3> ramp{hot, cool, bright};
            for (int i = kTrail; i >= 1; --i) {
                const auto n = static_cast<std::size_t>(i) % ramp.size();
                draw_figure(p, dance_ - i * 0.22, middle, 230, 214, blend(ramp.at(n), ink, 0.1 + i * 0.11));
            }
            draw_figure(p, dance_, middle, 230, 214, pale);
            break;
        }
        default: {  // three of them, the outer two in the mirror
            const double third = width / 3.0;
            const std::array<QColor, 3> back{bright, deep, hot};
            const std::array<QColor, 3> front{ink, pale, ink};
            const std::array<QColor, 3> ghost{blend(bright, pale, 0.6), cool, blend(hot, pale, 0.5)};
            for (int i = 0; i < 3; ++i) {
                const auto n = static_cast<std::size_t>(i);
                const QRectF panel(i * third, 0, third + 1, kHeight);
                p.setClipRect(panel);
                p.fillRect(panel, blend(back.at(n), pale, 0.2 * beat_));
                wires(front.at(n), front.at(n), front.at(n));  // they fly through all three, in each one's ink
                const double height = std::min(206.0, third * 1.9);
                const double floor = (kHeight + height) / 2 + 8;
                const double when = dance_ - (i == 1 ? 0 : 0.5);  // they answer her half a beat later
                draw_figure(p, when - 0.35, panel.center().x(), floor, height, ghost.at(n), i != 1);
                draw_figure(p, when, panel.center().x(), floor, height, front.at(n), i != 1);
            }
            p.setClipping(false);
            break;
        }
    }
    // the title, in the first half of a shot
    const QString text = (title.isEmpty() ? QStringLiteral("fileEm") : title.left(60)).toUpper();
    if (width >= 160 && into < 0.5) {
        QFont font(QStringLiteral("sans-serif"));
        font.setBold(true);
        font.setPixelSize(20);
        font.setStyleStrategy(QFont::NoAntialias);
        const int wide = QFontMetrics(font).horizontalAdvance(text);
        if (wide > width - 16) {
            font.setPixelSize(std::max(9, 20 * (width - 16) / wide));
        }
        const double in = std::min(1.0, into * SHOT_BEATS);  // it slides in on the first beat
        p.setFont(font);
        const QRectF strip(-width * (1 - in) * (1 - in), kHeight - 30, width, 24);
        p.fillRect(strip, word);
        p.setPen(word == ink ? pale : ink);
        p.drawText(strip.adjusted(8, 0, -8, 0), Qt::AlignVCenter | Qt::AlignLeft, text);
    }
    // from shot to shot: fades to the dark, and comes out of the light
    const double beats = into * SHOT_BEATS;
    QColor veil = pale;
    double cover = std::max(0.0, 1 - beats / 1.5);
    if (dance_ < 1.5) {
        veil = ink;  // the very first comes out of the dark
    }
    if (beats > SHOT_BEATS - 1) {
        veil = ink;
        cover = beats - (SHOT_BEATS - 1);
    }
    if (cover > 0) {
        veil.setAlphaF(static_cast<float>(cover * 0.85));
        p.fillRect(all, veil);
    }
}

void DemoScene::draw_figure(QPainter& p, double dance, double x, double floor, double height, const QColor& colour,
                            bool mirrored) const {
    const QTransform place(mirrored ? -height : height, 0, 0, height, x, floor);
    p.setPen(Qt::NoPen);
    p.setBrush(colour);
    p.setRenderHint(QPainter::Antialiasing);  // her curves stay smooth
    for (const QPolygonF& shape : dancer::figure(dance)) {
        p.drawPolygon(place.map(shape), Qt::WindingFill);
    }
    p.setRenderHint(QPainter::Antialiasing, false);
}

void DemoScene::draw_torn(QPainter& p, double x, double floor, double height, const QColor& light, const QColor& dark) {
    const QSize size = p.device() == nullptr ? QSize() : QSize(p.device()->width(), p.device()->height());
    if (layer_.size() != size) {
        layer_ = QImage(size, QImage::Format_ARGB32_Premultiplied);
    }
    layer_.fill(Qt::transparent);
    {
        QPainter figure(&layer_);
        figure.scale(kFine, kFine);
        draw_figure(figure, dance_, x, floor, height, light);
        // small blocks all over her, others with every quarter of a beat
        figure.setCompositionMode(QPainter::CompositionMode_SourceAtop);
        auto seed = static_cast<std::uint32_t>(dance_ * 4) * 7919u + 17u;
        const auto next = [&seed](int below) {
            seed = seed * 1664525u + 1013904223u;
            return static_cast<int>((seed >> 8) % static_cast<std::uint32_t>(std::max(1, below)));
        };
        const int left = static_cast<int>(x - height * 0.55);
        for (int i = 0; i < 1100; ++i) {
            const bool flat = next(2) == 0;
            figure.fillRect(left + next(static_cast<int>(height * 1.1)), next(kHeight), flat ? 3 + next(9) : 2,
                            flat ? 2 : 3 + next(7), dark);
        }
    }
    // every line aside, in teeth: wide ones after the beat, and nearly whole before the next
    const double wide = 5 + 26 * beat_ * beat_;
    constexpr int kTooth = 14 * kFine;
    p.save();
    p.resetTransform();  // line by line, in pixels
    for (int y = 0; y < size.height(); ++y) {
        const int tooth = y / kTooth;
        const double along = static_cast<double>(y % kTooth) / kTooth - 0.5;
        const double aside = along * wide * (tooth % 2 == 0 ? 1 : -1) + std::sin(y * 0.03 / kFine + dance_ * kPi) * 5;
        p.drawImage(QPoint(static_cast<int>(std::lround(aside * kFine)), y), layer_, QRect(0, y, size.width(), 1));
    }
    p.restore();
}

}  // namespace fileem::ui
