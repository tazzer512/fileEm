#include "ui/dancer.h"

#include <QPointF>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>

namespace fileem::ui::dancer {

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kThigh = 0.25;
constexpr double kShin = 0.25;
constexpr double kUpperArm = 0.15;
constexpr double kForearm = 0.135;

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

/// To the side of the way from a to b.
QPointF aside(const QPointF& a, const QPointF& b) {
    const double l = std::max(1e-9, distance(a, b));
    return {(a.y() - b.y()) / l, (b.x() - a.x()) / l};
}

/// A limb of two bones in one piece, so many thick (half) at its ends and its joint.
QPolygonF limb(const QPointF& a, const QPointF& joint, const QPointF& b, double at_a, double at_joint, double at_b) {
    const QPointF first = aside(a, joint);
    const QPointF second = aside(joint, b);
    QPointF middle = first + second;
    middle /= std::max(0.6, std::hypot(middle.x(), middle.y()));
    const QPointF calf = joint + (b - joint) * 0.35;
    const double thick = at_joint * 1.08;
    return QPolygonF{{a + first * at_a, joint + middle * at_joint, calf + second * thick, b + second * at_b,
                      b - second * at_b, calf - second * thick, joint - middle * at_joint, a - first * at_a}};
}

/// Knee of a leg from hip to foot; it bends outwards (`side`: -1 left, 1 right), and towards us as much.
QPointF knee_of(const QPointF& hip, const QPointF& foot, double side) {
    const double d = std::min(distance(hip, foot), kThigh + kShin);
    const double bend = std::sqrt(std::max(0.0, kThigh * kThigh - d * d / 4));
    const QPointF out = aside(hip, foot);
    return (hip + foot) / 2 + out * (out.x() * side < 0 ? -1 : 1) * bend * 0.6;
}

/// Points about `centre`, turned by `degrees` (to the right when positive).
QPointF turned(const QPointF& centre, double x, double y, double degrees) {
    const double r = degrees * kPi / 180;
    return centre + QPointF(x * std::cos(r) - y * std::sin(r), x * std::sin(r) + y * std::cos(r));
}

}  // namespace

std::vector<QPolygonF> figure(double dance) {
    const Pose pose = pose_of(dance);
    const double wide = pose[Width];
    const QPointF hips(pose[Sway], -(0.525 - pose[Drop]));
    const QPointF waist = hips + QPointF(-pose[Sway] * 0.25, -0.115);
    const QPointF chest = reach(waist, 0.13, 180 - pose[Lean]);
    const QPointF neck = reach(chest, 0.085, 180 - pose[Lean]);
    const QPointF head = reach(neck, 0.095, 180 - pose[Lean] * 0.5 - pose[Head]);
    const auto on_hips = [&](double x, double y) { return turned(hips, x * wide, y, pose[HipTilt]); };
    const auto on_chest = [&](double x, double y) { return turned(chest, x * wide, y, pose[Lean]); };

    std::vector<QPolygonF> out;
    // the body, shoulders to hips
    out.push_back({{on_chest(-0.028, -0.085), on_chest(-0.088, -0.062), on_chest(-0.082, 0.0), on_chest(-0.074, 0.045),
                    waist + QPointF(-0.054 * (0.4 + 0.6 * wide), 0), on_hips(-0.082, -0.045), on_hips(-0.096, 0.02),
                    on_hips(-0.07, 0.07), on_hips(0, 0.065), on_hips(0.07, 0.07), on_hips(0.096, 0.02),
                    on_hips(0.082, -0.045), waist + QPointF(0.054 * (0.4 + 0.6 * wide), 0), on_chest(0.074, 0.045),
                    on_chest(0.082, 0.0), on_chest(0.088, -0.062), on_chest(0.028, -0.085)}});
    // legs, in trousers that widen to the foot
    for (const double side : {-1.0, 1.0}) {
        const bool left = side < 0;
        const QPointF hip = on_hips(side * 0.047, 0.035);
        QPointF ankle(pose[left ? LeftFoot : RightFoot], -0.035 - pose[left ? LeftLift : RightLift]);
        const double far = distance(hip, ankle);
        if (far > kThigh + kShin) {
            ankle = hip + (ankle - hip) * ((kThigh + kShin) / far);
        }
        const QPointF knee = knee_of(hip, ankle, side);
        out.push_back(limb(hip, knee, ankle, 0.048 * (0.35 + 0.65 * wide), 0.034, 0.04));
        const double lifted = std::min(1.0, pose[left ? LeftLift : RightLift] / 0.1);
        const double toe = side * (0.075 - 0.025 * lifted);
        out.push_back({{ankle + QPointF(-side * 0.026, -0.012), ankle + QPointF(side * 0.026, -0.012),
                        ankle + QPointF(toe, 0.022 + 0.03 * lifted), ankle + QPointF(toe, 0.035 + 0.03 * lifted),
                        ankle + QPointF(-side * 0.026, 0.035)}});
    }
    // arms and hands
    for (const bool left : {true, false}) {
        const QPointF shoulder = on_chest(left ? -0.072 : 0.072, -0.045);
        const double upper = pose[left ? LeftArm : RightArm];
        const double lower = pose[left ? LeftHand : RightHand];
        const QPointF elbow = reach(shoulder, kUpperArm, upper);
        const QPointF wrist = reach(elbow, kForearm, lower);
        out.push_back(limb(shoulder, elbow, wrist, 0.027, 0.02, 0.013));
        const double wave = 14 * std::sin(dance * kPi + (left ? 0 : 1.6));  // the hands follow the arms loosely
        const QPointF tips = reach(wrist, 0.062, lower + wave);
        const QPointF across = aside(wrist, tips);
        const QPointF palm = wrist + (tips - wrist) * 0.45;
        out.push_back({{wrist + across * 0.012, palm + across * 0.022, tips + across * 0.008, tips - across * 0.008,
                        palm - across * 0.018, wrist - across * 0.012}});
    }
    // neck, head and long hair that comes after
    out.push_back({{neck + QPointF(-0.022, 0.012), head + QPointF(-0.018, 0.03), head + QPointF(0.018, 0.03),
                    neck + QPointF(0.022, 0.012)}});
    QPolygonF face;
    for (int i = 0; i < 10; ++i) {
        const double a = i * kPi / 5;
        face.push_back(head + QPointF(std::sin(a) * 0.04, -std::cos(a) * 0.056));
    }
    out.push_back(face);
    const Pose before = pose_of(dance - 0.45);
    const double moved = pose[Sway] - before[Sway] + (pose[Lean] - before[Lean] + pose[Head] - before[Head]) * 0.0035;
    const double fly = std::clamp(-moved * 1.5, -0.16, 0.16);
    const double up = std::abs(fly) * 0.35;
    out.push_back({{head + QPointF(-0.022, -0.066), head + QPointF(0.022, -0.066), head + QPointF(0.05, -0.035),
                    head + QPointF(0.06 + fly * 0.3, 0.05), head + QPointF(0.076 + fly * 0.8, 0.13 - up),
                    head + QPointF(0.045 + fly, 0.19 - up), head + QPointF(fly, 0.165 - up),
                    head + QPointF(-0.045 + fly, 0.19 - up), head + QPointF(-0.076 + fly * 0.8, 0.13 - up),
                    head + QPointF(-0.06 + fly * 0.3, 0.05), head + QPointF(-0.05, -0.035)}});
    return out;
}

}  // namespace fileem::ui::dancer
