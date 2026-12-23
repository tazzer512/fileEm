#include "ui/dancer.h"

#include <QPointF>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <utility>

namespace fileem::ui::dancer {

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kThigh = 0.25;
constexpr double kShin = 0.25;
constexpr double kUpperArm = 0.16;
constexpr double kForearm = 0.14;

/// Lengths in parts of her height; angles in degrees. Arms: from hanging down, to the right when positive. Tilts: the upper
/// end to the right when positive.
enum Part {
    Sway, Drop, HipTilt, Lean, Head, Width,  // hips aside and down, hips, chest, head, how far she faces us (1: fully)
    LeftArm, LeftHand, RightArm, RightHand,
    LeftFoot, LeftLift, RightFoot, RightLift,
    PARTS
};
using Pose = std::array<double, PARTS>;

constexpr std::array<Pose, 16> kPoses{{
    // hips from side to side, the arms rising
    {-0.05, 0.02, 9, 5, 7, 1.0, -70, -165, 50, 20, -0.10, 0, 0.12, 0},
    {0.05, 0.02, -9, -5, -7, 1.0, -100, -190, 80, 60, -0.12, 0, 0.10, 0},
    {-0.06, 0.03, 11, 7, 9, 1.0, -135, -200, 95, 150, -0.10, 0, 0.13, 0},
    {0.06, 0.03, -11, -7, -9, 1.0, -155, -215, 145, 205, -0.13, 0, 0.10, 0},
    // down with the hands above her, and up through a turn
    {0.00, 0.12, 4, -4, 10, 0.95, -160, -190, 160, 190, -0.17, 0, 0.17, 0},
    {-0.03, 0.05, 6, -9, -12, 0.75, -120, -150, 130, 215, -0.12, 0, 0.11, 0},
    {0.02, 0.00, -3, 8, 6, 0.48, -60, -20, 45, 95, -0.05, 0, 0.07, 0.02},
    {0.04, 0.03, -8, 5, 12, 0.75, -45, 35, 75, 110, -0.13, 0.03, 0.09, 0},
    // a wave through the arms, the weight over one leg and then the other
    {-0.07, 0.04, 10, -8, 10, 1.0, -110, -85, 80, 115, -0.10, 0, 0.17, 0},
    {-0.03, 0.01, 5, -3, 3, 1.0, -80, -120, 115, 75, -0.10, 0, 0.12, 0.03},
    {0.07, 0.04, -10, 8, -10, 1.0, -80, -115, 110, 85, -0.17, 0, 0.10, 0},
    {0.03, 0.01, -5, 3, -3, 1.0, -115, -75, 80, 120, -0.12, 0.03, 0.10, 0},
    // a knee up, a kick to the side, and hands on the hips
    {0.04, 0.00, -6, -8, -5, 0.9, -145, -120, 70, 160, -0.07, 0.20, 0.05, 0},
    {0.06, 0.02, -12, -15, 4, 1.0, -120, -100, 125, 175, -0.36, 0.17, 0.06, 0},
    {-0.05, 0.03, 10, 6, -10, 1.0, -48, 42, 48, -42, -0.10, 0, 0.13, 0},
    {0.05, 0.03, -10, -6, 12, 1.0, -48, 42, 105, 170, -0.13, 0, 0.10, 0},
}};

const Pose& pose_at(double beat) {
    const double size = static_cast<double>(kPoses.size());
    const double at = beat - size * std::floor(beat / size);
    return kPoses[static_cast<std::size_t>(at) % kPoses.size()];
}

/// Between the poses, without a stop at them: a curve through all of them, quicker towards the beat.
Pose pose_of(double dance) {
    const double beat = std::floor(dance);
    double t = dance - beat;
    t = 0.5 * t + 0.5 * t * t * (3 - 2 * t);
    const Pose& a = pose_at(beat - 1);
    const Pose& b = pose_at(beat);
    const Pose& c = pose_at(beat + 1);
    const Pose& d = pose_at(beat + 2);
    Pose out{};
    for (std::size_t i = 0; i < out.size(); ++i) {
        const double in = (c[i] - a[i]) * 0.4;
        const double away = (d[i] - b[i]) * 0.4;
        out[i] = b[i] + t * (in + t * (3 * (c[i] - b[i]) - 2 * in - away + t * (2 * (b[i] - c[i]) + in + away)));
    }
    out[LeftLift] = std::max(0.0, out[LeftLift]);
    out[RightLift] = std::max(0.0, out[RightLift]);
    out[Drop] += 0.012 * (1 - std::cos(dance * 2 * kPi));  // she bounces a little
    return out;
}

/// `length` from `from`, `degrees` from straight down (to the right when positive).
QPointF reach(const QPointF& from, double length, double degrees) {
    const double r = degrees * kPi / 180;
    return from + QPointF(std::sin(r) * length, std::cos(r) * length);
}

double distance(const QPointF& a, const QPointF& b) {
    return std::hypot(b.x() - a.x(), b.y() - a.y());
}

/// To the side of the way from a to b (to the left when it goes down).
QPointF aside(const QPointF& a, const QPointF& b) {
    const double l = std::max(1e-9, distance(a, b));
    return {(a.y() - b.y()) / l, (b.x() - a.x()) / l};
}

/// Points about `centre`, turned by `degrees` (to the right when positive).
QPointF turned(const QPointF& centre, double x, double y, double degrees) {
    const double r = degrees * kPi / 180;
    return centre + QPointF(x * std::cos(r) - y * std::sin(r), x * std::sin(r) + y * std::cos(r));
}

/// Between b and c on a smooth curve that comes from a and goes on to d.
template <class T>
T curve(const T& a, const T& b, const T& c, const T& d, double t) {
    return b + ((c - a) + ((a * 2 - b * 5 + c * 4 - d) + (b * 3 - a - c * 3 + d) * t) * t) * (t * 0.5);
}

/// A round outline through all the points.
QPolygonF rounded(const std::vector<QPointF>& through) {
    constexpr int kSteps = 6;
    const std::size_t n = through.size();
    QPolygonF out;
    for (std::size_t i = 0; i < n; ++i) {
        for (int k = 0; k < kSteps; ++k) {
            out.push_back(curve(through[(i + n - 1) % n], through[i], through[(i + 1) % n], through[(i + 2) % n],
                                static_cast<double>(k) / kSteps));
        }
    }
    return out;
}

/// How thick a limb is to either side at `at` (0 to 1) of its length.
struct Girth {
    double at, left, right;
};

/// Flesh around a line of points: as thick as `girths` say, with smooth changes.
QPolygonF flesh(const std::vector<QPointF>& line, const std::vector<Girth>& girths) {
    std::vector<double> along{0};
    for (std::size_t i = 1; i < line.size(); ++i) {
        along.push_back(along.back() + distance(line[i - 1], line[i]));
    }
    QPolygonF left;
    QPolygonF right;
    std::size_t g = 0;
    for (std::size_t i = 0; i < line.size(); ++i) {
        const double at = along[i] / std::max(1e-9, along.back());
        while (g + 2 < girths.size() && at > girths[g + 1].at) {
            ++g;
        }
        const Girth& a = girths[g == 0 ? 0 : g - 1];
        const Girth& b = girths[g];
        const Girth& c = girths[g + 1];
        const Girth& d = girths[std::min(g + 2, girths.size() - 1)];
        const double t = std::clamp((at - b.at) / (c.at - b.at), 0.0, 1.0);
        const QPointF side = aside(line[i == 0 ? 0 : i - 1], line[std::min(i + 1, line.size() - 1)]);
        left.push_back(line[i] + side * curve(a.left, b.left, c.left, d.left, t));
        right.push_back(line[i] - side * curve(a.right, b.right, c.right, d.right, t));
    }
    for (qsizetype i = right.size(); i-- > 0;) {
        left.push_back(right[i]);
    }
    return left;
}

/// Two bones as a line that goes round the joint in a bend, not a corner.
std::vector<QPointF> bones(const QPointF& a, const QPointF& joint, const QPointF& b) {
    constexpr int kSteps = 8;
    constexpr double kBend = 0.17;  // of each bone
    const QPointF in = joint + (a - joint) * kBend;
    const QPointF away = joint + (b - joint) * kBend;
    std::vector<QPointF> out;
    for (int i = 0; i < kSteps; ++i) {
        out.push_back(a + (in - a) * (static_cast<double>(i) / kSteps));
    }
    for (int i = 0; i < kSteps; ++i) {
        const double t = static_cast<double>(i) / kSteps;
        out.push_back(in * ((1 - t) * (1 - t)) + joint * (2 * t * (1 - t)) + away * (t * t));
    }
    for (int i = 0; i <= kSteps; ++i) {
        out.push_back(away + (b - away) * (static_cast<double>(i) / kSteps));
    }
    return out;
}

/// The round of a shoulder or a hip.
QPolygonF ball(const QPointF& centre, double radius) {
    QPolygonF out;
    for (int i = 0; i < 24; ++i) {
        out.push_back(centre + QPointF(std::sin(i * kPi / 12), std::cos(i * kPi / 12)) * radius);
    }
    return out;
}

/// Where the parts of her are, for a pose.
struct Body {
    QPointF hips, waist, chest, neck, head;
    double head_tilt;
    double profile;  // 0: faces us, 1: turned to the right
};

Body body_of(const Pose& pose) {
    Body b{};
    b.hips = QPointF(pose[Sway], -(0.525 - pose[Drop]));
    b.waist = b.hips + QPointF(-pose[Sway] * 0.25, -0.115);
    b.chest = reach(b.waist, 0.13, 180 - pose[Lean]);
    b.neck = reach(b.chest, 0.085, 180 - pose[Lean]);
    b.head_tilt = pose[Lean] * 0.5 + pose[Head];
    b.head = reach(b.neck, 0.1, 180 - b.head_tilt);
    b.profile = std::clamp((1 - pose[Width]) * 1.6, 0.0, 1.0);
    return b;
}

QPolygonF torso(const Pose& pose, const Body& b) {
    const double wide = pose[Width];
    const double deep = b.profile;
    const double shoulders = 0.35 + 0.65 * wide;
    const double trunk = 0.5 + 0.5 * wide;
    const auto on_chest = [&](double x, double y) { return turned(b.chest, x, y, pose[Lean]); };
    const auto on_hips = [&](double x, double y) { return turned(b.hips, x, y, pose[HipTilt]); };
    // down her right, our left (the back, when she turns), and up the other side
    return rounded({
        on_chest(-0.016, -0.090),
        on_chest(-0.032, -0.083),
        on_chest(-0.056 * shoulders, -0.071),
        on_chest(-0.088 * shoulders, -0.052),
        on_chest(-0.090 * shoulders - 0.004 * deep, -0.018),
        on_chest(-0.080 * trunk - 0.004 * deep, 0.020),
        on_chest(-0.068 * trunk, 0.062),
        b.waist + QPointF(-0.057 * trunk + 0.010 * deep, 0.005),
        on_hips(-0.074 * trunk - 0.006 * deep, -0.060),
        on_hips(-0.092 * trunk - 0.022 * deep, -0.010),
        on_hips(-0.086 * trunk - 0.020 * deep, 0.032),
        on_hips(-0.045 * trunk, 0.070),
        on_hips(0, 0.066),
        on_hips(0.045 * trunk, 0.070),
        on_hips(0.086 * trunk - 0.012 * deep, 0.032),
        on_hips(0.092 * trunk - 0.010 * deep, -0.010),
        on_hips(0.074 * trunk, -0.060),
        b.waist + QPointF(0.057 * trunk + 0.004 * deep, 0.005),
        on_chest(0.068 * trunk + 0.004 * deep, 0.058),
        on_chest(0.080 * trunk + 0.018 * deep, 0.020),
        on_chest(0.090 * shoulders + 0.012 * deep, -0.018),
        on_chest(0.088 * shoulders, -0.052),
        on_chest(0.056 * shoulders, -0.071),
        on_chest(0.032, -0.083),
        on_chest(0.016, -0.090),
    });
}

void add_leg(std::vector<QPolygonF>& out, const Pose& pose, const Body& b, double side) {
    const bool left = side < 0;
    const double wide = 0.35 + 0.65 * pose[Width];
    const double lift = pose[left ? LeftLift : RightLift];
    const QPointF hip = turned(b.hips, side * 0.047 * wide, 0.020, pose[HipTilt]);
    // the feet nearer together than the poses say, but for a leg in the air
    const double stance = pose[left ? LeftFoot : RightFoot] * (lift > 0.1 ? 1 : 0.72 + 2.8 * lift);
    QPointF ankle(stance, -0.045 - lift);
    const double far = distance(hip, ankle);
    if (far > kThigh + kShin) {
        ankle = hip + (ankle - hip) * ((kThigh + kShin) / far);
    }
    // knee and toes point outwards when she faces us, and forwards when she turns
    const double ahead = side + (1 - side) * b.profile;
    const double reached = distance(hip, ankle);
    const double bend = std::sqrt(std::max(0.0, kThigh * kThigh - reached * reached / 4));
    const QPointF knee = (hip + ankle) / 2 - aside(hip, ankle) * (ahead * bend * (0.42 + 0.3 * b.profile + 1.2 * std::min(lift, 0.15)));
    // the outer side is fuller, the calf highest on the inside
    std::vector<Girth> girths{{0.00, 0.049, 0.046}, {0.12, 0.049, 0.049}, {0.28, 0.043, 0.043}, {0.42, 0.034, 0.032},
                              {0.50, 0.029, 0.028}, {0.56, 0.027, 0.028}, {0.66, 0.031, 0.031}, {0.77, 0.026, 0.024},
                              {0.90, 0.016, 0.014}, {1.00, 0.0135, 0.0135}};
    if (!left) {
        for (Girth& g : girths) {
            std::swap(g.left, g.right);
        }
    }
    out.push_back(flesh(bones(hip, knee, ankle), girths));
    out.push_back(ball(hip, 0.0485));
    // a shoe with a low heel; in the air the toes hang
    const double to = ahead < 0 ? -1 : 1;
    const double lifted = std::min(1.0, lift / 0.1);
    const auto on_foot = [&](double x, double y) {
        const double along = x > 0.018 ? 0.018 + (x - 0.018) * std::max(0.25, std::abs(ahead)) : x;
        return turned(ankle, to * along, y, to * 38 * lifted);
    };
    out.push_back(rounded({on_foot(-0.0135, -0.022), on_foot(-0.017, 0.004), on_foot(-0.021, 0.022), on_foot(-0.017, 0.043),
                           on_foot(-0.006, 0.043), on_foot(0.006, 0.031), on_foot(0.028, 0.041), on_foot(0.060, 0.045),
                           on_foot(0.079, 0.041), on_foot(0.068, 0.027), on_foot(0.040, 0.012), on_foot(0.018, -0.006),
                           on_foot(0.0135, -0.022)}));
}

void add_arm(std::vector<QPolygonF>& out, const Pose& pose, const Body& b, bool left, double dance) {
    const double upper = pose[left ? LeftArm : RightArm];
    const double lower = pose[left ? LeftHand : RightHand];
    const double side = left ? -1 : 1;
    // the shoulder goes up with a raised arm, and in a little
    const double raised = std::clamp((std::abs(upper) - 60) / 100, 0.0, 1.0);
    const QPointF shoulder = turned(b.chest, side * (0.074 - 0.010 * raised) * (0.35 + 0.65 * pose[Width]),
                                    -0.040 - 0.020 * raised, pose[Lean]);
    const QPointF elbow = reach(shoulder, kUpperArm, upper);
    const QPointF wrist = reach(elbow, kForearm, lower);
    out.push_back(flesh(bones(shoulder, elbow, wrist),
                        {{0.00, 0.025, 0.025}, {0.10, 0.027, 0.027}, {0.28, 0.0235, 0.0235}, {0.46, 0.0185, 0.0185},
                         {0.54, 0.0180, 0.0180}, {0.65, 0.0200, 0.0200}, {0.82, 0.0145, 0.0145}, {1.00, 0.0100, 0.0100}}));
    out.push_back(ball(shoulder, 0.0255));
    // the hand follows the arm loosely: a palm, fingers a little curved, and the thumb on the inside
    const double wave = 14 * std::sin(dance * kPi + (left ? 0 : 1.6));
    const double way = lower + wave;
    const QPointF knuckles = reach(wrist, 0.036, way);
    const QPointF tips = reach(knuckles, 0.044, way + wave * 0.8 + side * 6);
    out.push_back(flesh(bones(reach(wrist, -0.010, lower), knuckles, tips),
                        {{0.0, 0.0095, 0.0095}, {0.2, 0.0115, 0.0115}, {0.42, 0.0155, 0.0155}, {0.62, 0.0140, 0.0140},
                         {0.85, 0.0105, 0.0105}, {1.0, 0.0045, 0.0045}}));
    const QPointF root = reach(wrist, 0.010, way);
    const QPointF joint = reach(root, 0.022, way - side * 36);
    out.push_back(flesh(bones(root, joint, reach(joint, 0.016, way - side * 10)),
                        {{0.0, 0.0085, 0.0085}, {0.6, 0.0060, 0.0060}, {1.0, 0.0030, 0.0030}}));
}

void add_head(std::vector<QPolygonF>& out, const Body& b, double dance) {
    const double deep = b.profile;
    const auto on_head = [&](double x, double y) { return turned(b.head, x, y, b.head_tilt); };
    out.push_back(flesh(bones(b.chest + (b.neck - b.chest) * 0.55, b.neck, b.head),
                        {{0.0, 0.040, 0.040}, {0.22, 0.027, 0.027}, {0.45, 0.0205, 0.0205}, {1.0, 0.0225, 0.0225}}));
    // hair combed back, cheeks and chin; from the side also brow, nose and the back of the head
    out.push_back(rounded({on_head(0, -0.070), on_head(0.030, -0.060), on_head(0.045, -0.030), on_head(0.0425 + 0.004 * deep, -0.004),
                           on_head(0.040 + 0.016 * deep, 0.012), on_head(0.034 + 0.012 * deep, 0.032),
                           on_head(0.018 + 0.018 * deep, 0.053), on_head(0.008 * deep, 0.060),
                           on_head(-0.018 + 0.012 * deep, 0.053), on_head(-0.034 + 0.006 * deep, 0.032),
                           on_head(-0.0425 - 0.006 * deep, 0.004), on_head(-0.046 - 0.014 * deep, -0.030),
                           on_head(-0.030 - 0.008 * deep, -0.060)}));
    // long hair: the further down, the later it comes after her head
    constexpr int kLocks = 14;
    std::vector<QPointF> tail;
    for (int i = 0; i <= kLocks; ++i) {
        const double down = static_cast<double>(i) / kLocks;
        const Body then = body_of(pose_of(dance - 0.55 * down));
        const QPointF root = turned(then.head, -0.010 - 0.024 * then.profile, -0.036, then.head_tilt);
        const QPointF late = (then.head - b.head) * (0.9 * down);  // it swings out further than she went
        tail.push_back(root + late + QPointF(-0.026 * std::sin(down * kPi * 0.6) + 0.010 * std::sin(down * 7 - dance * kPi),
                                             0.215 * down));
    }
    out.push_back(flesh(tail, {{0.0, 0.036, 0.036}, {0.2, 0.046, 0.044}, {0.5, 0.050, 0.044}, {0.8, 0.036, 0.032},
                               {1.0, 0.008, 0.008}}));
}

}  // namespace

std::vector<QPolygonF> figure(double dance) {
    const Pose pose = pose_of(dance);
    const Body body = body_of(pose);
    std::vector<QPolygonF> out;
    out.push_back(torso(pose, body));
    for (const double side : {-1.0, 1.0}) {
        add_leg(out, pose, body, side);
    }
    for (const bool left : {true, false}) {
        add_arm(out, pose, body, left, dance);
    }
    add_head(out, body, dance);
    return out;
}

}  // namespace fileem::ui::dancer
