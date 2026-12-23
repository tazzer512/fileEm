#include "ui/demo_scene.h"

#include <QFont>
#include <QFontMetrics>
#include <QLineF>
#include <QPainterPath>
#include <QPolygonF>
#include <algorithm>
#include <cmath>
#include <cstdint>

#include "ui/visuals.h"

namespace fileem::ui {

namespace {

constexpr int kHeight = 180;  // the scene's own pixels
constexpr double kPi = 3.14159265358979323846;

struct Scheme {
    QRgb sky_top, sky_bottom;
    std::array<QRgb, 3> copper;
    QRgb floor, cube, text_top, text_bottom, body, edge;
};
constexpr std::array<Scheme, visuals::COLOURS> kSchemes{{
    // a sunset
    {0xff14062e, 0xff5a1650, {0xffff7a1a, 0xffe0286a, 0xffffc83a}, 0xffff5a8a, 0xffffd070, 0xfffff2a0, 0xffff6a20, 0xff0a0416, 0xffffb060},
    // the Workbench's blue
    {0xff020a2c, 0xff0a3a7a, {0xff2a80ff, 0xff20c8e8, 0xffd8f0ff}, 0xff40a0ff, 0xffff9030, 0xffffffff, 0xff40b0ff, 0xff020818, 0xff80e0ff},
    // acid
    {0xff04140a, 0xff1a3a10, {0xff30e050, 0xffd030e0, 0xffe8f040}, 0xff50ff70, 0xfff050ff, 0xfff0ff90, 0xff30d050, 0xff040c06, 0xffc0ff60},
}};

/// The dancer's joints: degrees from hanging down, outwards or to the right; `sway` and `lift` in parts of the height.
struct Pose {
    double sway, lift, lean, head;
    double left_arm, left_hand, right_arm, right_hand;
    double left_leg, left_foot, right_leg, right_foot;
};
constexpr std::array<Pose, 8> kPoses{{
    {-0.04, 0.00, 6, -8, -150, -175, 60, 130, -8, -2, 20, 4},     // left arm up, hip to the left
    {0.00, 0.03, 0, 0, -120, -190, 120, 190, -6, -6, 6, 6},       // both up, on the toes
    {0.04, 0.00, -6, 8, -60, -130, 150, 175, -20, -4, 8, 2},      // the other way round
    {0.00, 0.03, 0, 0, -80, -20, 80, 20, -10, 2, 10, -2},         // hands to the hips
    {-0.05, -0.02, 10, -10, -95, -90, 95, 90, -26, 6, 14, -10},   // a step to the left, arms wide
    {0.00, 0.03, -4, 6, -165, -150, 165, 150, -4, -4, 30, -30},   // a knee up, hands together overhead
    {0.05, -0.02, -10, 10, -95, -90, 95, 90, -14, 10, 26, -6},    // a step to the right
    {0.00, 0.03, 4, -6, -40, -140, 40, 140, -30, 30, 4, 4},       // the other knee
}};

double mix(double a, double b, double t) {
    return a + (b - a) * t;
}

Pose between(const Pose& a, const Pose& b, double t) {
    return {mix(a.sway, b.sway, t),           mix(a.lift, b.lift, t),           mix(a.lean, b.lean, t),
            mix(a.head, b.head, t),           mix(a.left_arm, b.left_arm, t),   mix(a.left_hand, b.left_hand, t),
            mix(a.right_arm, b.right_arm, t), mix(a.right_hand, b.right_hand, t), mix(a.left_leg, b.left_leg, t),
            mix(a.left_foot, b.left_foot, t), mix(a.right_leg, b.right_leg, t), mix(a.right_foot, b.right_foot, t)};
}

/// `length` from `from`, `degrees` from straight down (to the right when positive).
QPointF reach(const QPointF& from, double length, double degrees) {
    const double r = degrees * kPi / 180;
    return from + QPointF(std::sin(r) * length, std::cos(r) * length);
}

}  // namespace

DemoScene::DemoScene() {
    std::uint32_t seed = 1987;
    const auto next = [&seed] {
        seed = seed * 1664525u + 1013904223u;
        return (seed >> 8) / 16777216.0;
    };
    for (Star& s : stars_) {
        s = {next(), next(), 0.03 + 0.12 * next()};
    }
}

void DemoScene::step(double seconds, std::span<const float> levels) {
    seconds = std::clamp(seconds, 0.0, 0.25);
    levels_.assign(levels.begin(), levels.end());
    time_ += seconds;
    since_beat_ += seconds;
    // a beat: the bass well above what it was lately
    const std::size_t low = std::max<std::size_t>(1, levels_.size() / 5);
    double bass = 0;
    for (std::size_t i = 0; i < low && i < levels_.size(); ++i) {
        bass += static_cast<double>(levels_[i]);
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
    }
    dance_ += seconds / beat_length_;
    for (Star& s : stars_) {
        s.x -= s.speed * seconds;
        if (s.x < 0) {
            s.x += 1;
        }
    }
}

void DemoScene::paint(QPainter& p, const QRect& area, const QString& title, int colours) {
    if (area.width() < 16 || area.height() < 16) {
        return;
    }
    const int width = std::clamp(area.width() * kHeight / area.height(), 80, 640);
    if (canvas_.width() != width) {
        canvas_ = QImage(width, kHeight, QImage::Format_RGB32);
    }
    {
        QPainter small(&canvas_);
        draw(small, width, title, colours);
    }
    p.setRenderHint(QPainter::SmoothPixmapTransform, false);
    p.drawImage(area, canvas_);
}

void DemoScene::draw(QPainter& p, int width, const QString& title, int colours) {
    const Scheme& c = kSchemes.at(static_cast<std::size_t>(std::clamp(colours, 0, visuals::COLOURS - 1)));
    const int floor = 132;
    QLinearGradient sky(0, 0, 0, floor);
    sky.setColorAt(0, QColor(c.sky_top));
    sky.setColorAt(1, QColor(c.sky_bottom).lighter(100 + static_cast<int>(60 * beat_)));
    p.fillRect(0, 0, width, floor, sky);
    for (const Star& s : stars_) {
        const int light = static_cast<int>(90 + 1300 * (s.speed - 0.03));
        p.fillRect(static_cast<int>(s.x * width), static_cast<int>(s.y * floor), s.speed > 0.1 ? 2 : 1, 1,
                   QColor(std::min(255, light), std::min(255, light), std::min(255, light + 30)));
    }
    // copper bars, weaving
    for (int bar = 0; bar < 6; ++bar) {
        const double y = 46 + 30 * std::sin(time_ * 1.7 + bar * 0.55) + 8 * std::sin(time_ * 3.1 + bar);
        const QColor colour(c.copper.at(static_cast<std::size_t>(bar) % c.copper.size()));
        for (int line = -5; line <= 5; ++line) {
            QColor shade = colour.lighter(170 - 26 * std::abs(line)).darker(100 + 14 * std::abs(line));
            shade.setAlpha(230 - 26 * std::abs(line));
            p.fillRect(0, static_cast<int>(y) + line, width, 1, shade);
        }
    }
    // the floor: lines that run towards the viewer
    p.fillRect(0, floor, width, kHeight - floor, QColor(c.sky_top).darker(140));
    QColor grid(c.floor);
    for (int i = 0; i < 9; ++i) {
        const double depth = (i + 1 - std::fmod(time_ * 1.5, 1.0)) / 9;
        grid.setAlpha(40 + static_cast<int>(120 * (1 - depth)));
        p.fillRect(0, floor + static_cast<int>((kHeight - floor) * std::pow(1 - depth, 2.2)), width, 1, grid);
    }
    grid.setAlpha(110);
    p.setPen(grid);
    for (int i = -10; i <= 10; ++i) {
        p.drawLine(QPointF(width / 2.0 + i * width / 26.0, floor), QPointF(width / 2.0 + i * width / 5.0, kHeight));
    }
    // ProTracker's level bars: green at the foot, then yellow, red at the top
    const int columns = std::clamp(width / 14, 6, 32);
    for (int i = 0; i < columns && !levels_.empty(); ++i) {
        const double level = std::clamp(static_cast<double>(levels_[static_cast<std::size_t>(i) * levels_.size() /
                                                                    static_cast<std::size_t>(columns)]), 0.0, 1.0);
        const int x = i * width / columns + 2;
        const int bar = std::max(3, width / columns - 4);
        for (int y = 0; y < static_cast<int>(level * 62); y += 2) {
            p.fillRect(x, floor - 2 - y, bar, 1, visuals::level_colour(y / 60.0, 0));
        }
    }
    p.setRenderHint(QPainter::Antialiasing, false);
    if (width >= 200) {
        draw_cube(p, width * 0.17, 60, 21 + 7 * beat_, QColor(c.cube));
        draw_cube(p, width * 0.83, 60, 21 + 7 * beat_, QColor(c.cube));
    }
    // a light behind the dancer, brighter at the beat
    QRadialGradient light(width / 2.0, 84, 78);
    QColor glow(c.edge);
    glow.setAlpha(70 + static_cast<int>(110 * beat_));
    light.setColorAt(0, glow);
    glow.setAlpha(0);
    light.setColorAt(1, glow);
    p.fillRect(QRectF(width / 2.0 - 78, 6, 156, 156), light);
    draw_dancer(p, width / 2.0, floor + 14, 116, QColor(c.body), QColor(c.edge));
    draw_text(p, width, title, QColor(c.text_top), QColor(c.text_bottom));
}

void DemoScene::draw_dancer(QPainter& p, double x, double floor, double height, const QColor& body,
                            const QColor& edge) const {
    const auto step = static_cast<std::size_t>(dance_);
    double t = dance_ - std::floor(dance_);
    t = t * t * (3 - 2 * t);  // she arrives at a pose at the beat and rests in it for a moment
    const Pose pose = between(kPoses[step % kPoses.size()], kPoses[(step + 1) % kPoses.size()], t);

    const double leg = height * 0.245;
    const double arm = height * 0.165;
    const QPointF hip(x + pose.sway * height, floor - 2 * leg + 2 - pose.lift * height);
    const QPointF neck = reach(hip, height * 0.29, 180 - pose.lean);
    const QPointF head = reach(neck, height * 0.105, 180 - pose.lean - pose.head);
    const QPointF left_shoulder = neck + QPointF(-height * 0.065, height * 0.03);
    const QPointF right_shoulder = neck + QPointF(height * 0.065, height * 0.03);
    const QPointF left_elbow = reach(left_shoulder, arm, pose.left_arm);
    const QPointF right_elbow = reach(right_shoulder, arm, pose.right_arm);
    const QPointF left_hand = reach(left_elbow, arm, pose.left_hand);
    const QPointF right_hand = reach(right_elbow, arm, pose.right_hand);
    const QPointF left_hip = hip + QPointF(-height * 0.035, 0);
    const QPointF right_hip = hip + QPointF(height * 0.035, 0);
    const QPointF left_knee = reach(left_hip, leg, pose.left_leg);
    const QPointF right_knee = reach(right_hip, leg, pose.right_leg);
    const QPointF left_foot = reach(left_knee, leg, pose.left_foot);
    const QPointF right_foot = reach(right_knee, leg, pose.right_foot);

    // the dress: a fitted top and a wide skirt to the knees that swings after the hips
    const double swing = std::sin(dance_ * kPi) * height * 0.05 - pose.sway * height * 0.8;
    QPainterPath dress(left_shoulder + QPointF(1, -1));
    dress.lineTo(right_shoulder + QPointF(-1, -1));
    dress.quadTo(mix(neck.x(), hip.x(), 0.6) + height * 0.02, mix(neck.y(), hip.y(), 0.55), hip.x() + height * 0.06, hip.y() - 3);
    dress.quadTo(hip.x() + height * 0.12 + swing, hip.y() + height * 0.08, hip.x() + height * 0.19 + swing, hip.y() + height * 0.21);
    dress.quadTo(hip.x() + swing, hip.y() + height * 0.26, hip.x() - height * 0.19 + swing, hip.y() + height * 0.21);
    dress.quadTo(hip.x() - height * 0.12 + swing, hip.y() + height * 0.08, hip.x() - height * 0.06, hip.y() - 3);
    dress.quadTo(mix(neck.x(), hip.x(), 0.6) - height * 0.02, mix(neck.y(), hip.y(), 0.55), left_shoulder.x() + 1, left_shoulder.y() - 1);
    // her hair, tied up, flies the other way
    const double fly = std::sin(dance_ * kPi - 0.9) * height * 0.09;
    QPainterPath hair(head + QPointF(0, -height * 0.045));
    hair.quadTo(head.x() + fly * 1.4, head.y() - height * 0.05, head.x() + fly * 1.9, head.y() + height * 0.1);

    p.setRenderHint(QPainter::Antialiasing, true);
    // twice: a little bigger in the edge's colour, then the silhouette
    for (const bool outline : {true, false}) {
        const double more = outline ? 2.4 : 0;
        const QColor& colour = outline ? edge : body;
        const auto limb = [&](const QPointF& a, const QPointF& b, double thick) {
            p.setPen(QPen(colour, thick + more, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            p.drawLine(a, b);
        };
        limb(left_hip, left_knee, height * 0.05);
        limb(left_knee, left_foot, height * 0.036);
        limb(right_hip, right_knee, height * 0.05);
        limb(right_knee, right_foot, height * 0.036);
        limb(left_foot, left_foot + QPointF(-height * 0.045, 1), height * 0.03);
        limb(right_foot, right_foot + QPointF(height * 0.045, 1), height * 0.03);
        limb(left_shoulder, left_elbow, height * 0.034);
        limb(left_elbow, left_hand, height * 0.027);
        limb(right_shoulder, right_elbow, height * 0.034);
        limb(right_elbow, right_hand, height * 0.027);
        limb(neck, head, height * 0.034);
        p.setPen(QPen(colour, height * 0.04 + more, Qt::SolidLine, Qt::RoundCap));
        p.setBrush(Qt::NoBrush);
        p.drawPath(hair);
        p.setPen(QPen(colour, std::max(0.1, more)));
        p.setBrush(colour);
        p.drawEllipse(head, height * 0.05, height * 0.06);
        p.drawPath(dress);
    }
    p.setBrush(Qt::NoBrush);
    p.setRenderHint(QPainter::Antialiasing, false);
}

void DemoScene::draw_cube(QPainter& p, double x, double y, double size, const QColor& colour) const {
    std::array<QPointF, 8> corners;
    const double a = time_ * 1.1;
    const double b = time_ * 0.7;
    for (std::size_t i = 0; i < corners.size(); ++i) {
        const double cx = (i & 1) != 0 ? 1 : -1;
        const double cy = (i & 2) != 0 ? 1 : -1;
        const double cz = (i & 4) != 0 ? 1 : -1;
        const double x1 = cx * std::cos(a) - cz * std::sin(a);
        const double z1 = cx * std::sin(a) + cz * std::cos(a);
        const double y1 = cy * std::cos(b) - z1 * std::sin(b);
        const double z2 = cy * std::sin(b) + z1 * std::cos(b);
        const double near = 4 / (4 + z2);
        corners[i] = QPointF(x + x1 * size * near * 0.7, y + y1 * size * near * 0.7);
    }
    p.setPen(QPen(colour, 1));
    for (std::size_t i = 0; i < corners.size(); ++i) {
        for (const std::size_t bit : {1u, 2u, 4u}) {
            if ((i & bit) == 0) {
                p.drawLine(corners[i], corners[i | bit]);
            }
        }
    }
}

void DemoScene::draw_text(QPainter& p, int width, const QString& title, const QColor& top, const QColor& bottom) const {
    const QString text = QStringLiteral("***  ") + (title.isEmpty() ? QStringLiteral("fileEm") : title.left(200).toUpper()) +
                         QStringLiteral("  ***   FILEEM PRESENTS A LITTLE MUSIC DEMO ... TURN IT UP AND DANCE ...      ");
    QFont font(QStringLiteral("monospace"));
    font.setStyleHint(QFont::Monospace);
    font.setBold(true);
    font.setPixelSize(16);
    font.setStyleStrategy(QFont::NoAntialias);
    p.setFont(font);
    const int letter = std::max(6, QFontMetrics(font).horizontalAdvance(QLatin1Char('M')) + 1);
    const double whole = static_cast<double>(text.size()) * letter;
    const double start = width - std::fmod(time_ * 62, whole + width);
    const auto first = static_cast<qsizetype>(std::max(0.0, std::floor(-start / letter)));
    for (qsizetype i = first; i < text.size(); ++i) {
        const double x = start + static_cast<double>(i) * letter;
        if (x > width) {
            break;
        }
        const double y = 166 + 6 * std::sin(x * 0.035 + time_ * 3);
        p.setPen(QColor(0, 0, 0));
        p.drawText(QPointF(std::round(x) + 1, std::round(y) + 1), text.mid(i, 1));
        const double t = 0.5 + 0.5 * std::sin(x * 0.02 + time_ * 2);
        p.setPen(QColor(static_cast<int>(mix(top.red(), bottom.red(), t)), static_cast<int>(mix(top.green(), bottom.green(), t)),
                        static_cast<int>(mix(top.blue(), bottom.blue(), t))));
        p.drawText(QPointF(std::round(x), std::round(y)), text.mid(i, 1));
    }
}

}  // namespace fileem::ui
