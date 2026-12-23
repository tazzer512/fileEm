#include "ui/wireframes.h"

#include <QLineF>
#include <QPen>
#include <QPointF>
#include <algorithm>
#include <cmath>
#include <cstddef>

namespace fileem::ui {

namespace {

constexpr double kPi = 3.14159265358979323846;
using Point = Wireframes::Point;
using Mesh = Wireframes::Mesh;

double distance(const Point& a, const Point& b) {
    return std::hypot(a[0] - b[0], a[1] - b[1], a[2] - b[2]);
}

/// A regular solid: its corners brought to 1 from the middle, and a line between all that are nearest to each other.
Mesh regular(std::vector<Point> corners) {
    Mesh m;
    for (Point& c : corners) {
        const double length = std::hypot(c[0], c[1], c[2]);
        for (double& v : c) {
            v /= length;
        }
    }
    double side = 2;
    for (std::size_t i = 1; i < corners.size(); ++i) {
        side = std::min(side, distance(corners[0], corners[i]));
    }
    for (std::size_t i = 0; i < corners.size(); ++i) {
        for (std::size_t j = i + 1; j < corners.size(); ++j) {
            if (distance(corners[i], corners[j]) < side * 1.01) {
                m.lines.emplace_back(static_cast<int>(i), static_cast<int>(j));
            }
        }
    }
    m.points = std::move(corners);
    return m;
}

/// The corners (0, ±a, ±b) and the same with the axes moved round.
void add_rounds(std::vector<Point>& out, double a, double b) {
    for (const double y : {-a, a}) {
        for (const double z : {-b, b}) {
            out.push_back({0, y, z});
            out.push_back({z, 0, y});
            out.push_back({y, z, 0});
        }
    }
}

std::vector<Point> cube_corners() {
    std::vector<Point> out;
    for (const double x : {-1.0, 1.0}) {
        for (const double y : {-1.0, 1.0}) {
            for (const double z : {-1.0, 1.0}) {
                out.push_back({x, y, z});
            }
        }
    }
    return out;
}

/// Parallels and meridians, with the poles.
Mesh globe() {
    constexpr int kRound = 10;
    constexpr int kParallels = 5;
    Mesh m;
    for (int row = 0; row < kParallels; ++row) {
        const double up = kPi * (row + 1) / (kParallels + 1);
        for (int i = 0; i < kRound; ++i) {
            const double round = 2 * kPi * i / kRound;
            m.points.push_back({std::sin(up) * std::cos(round), std::cos(up), std::sin(up) * std::sin(round)});
            m.lines.emplace_back(row * kRound + i, row * kRound + (i + 1) % kRound);
            if (row > 0) {
                m.lines.emplace_back((row - 1) * kRound + i, row * kRound + i);
            }
        }
    }
    constexpr int kTop = kParallels * kRound;
    m.points.push_back({0, 1, 0});
    m.points.push_back({0, -1, 0});
    for (int i = 0; i < kRound; ++i) {
        m.lines.emplace_back(kTop, i);
        m.lines.emplace_back(kTop + 1, (kParallels - 1) * kRound + i);
    }
    return m;
}

Mesh ring() {
    constexpr int kRound = 14;
    constexpr int kTube = 6;
    constexpr double kThick = 0.3;
    Mesh m;
    for (int i = 0; i < kRound; ++i) {
        const double round = 2 * kPi * i / kRound;
        for (int j = 0; j < kTube; ++j) {
            const double tube = 2 * kPi * j / kTube;
            const double out = 1 - kThick + kThick * std::cos(tube);
            m.points.push_back({out * std::cos(round), kThick * std::sin(tube), out * std::sin(round)});
            m.lines.emplace_back(i * kTube + j, i * kTube + (j + 1) % kTube);
            m.lines.emplace_back(i * kTube + j, (i + 1) % kRound * kTube + j);
        }
    }
    return m;
}

void turn(double& a, double& b, double angle) {
    const double s = std::sin(angle);
    const double c = std::cos(angle);
    const double was = a;
    a = was * c - b * s;
    b = was * s + b * c;
}

}  // namespace

const Mesh& Wireframes::mesh(Kind kind) {
    static const std::array<Mesh, KINDS> all = [] {
        const double golden = (1 + std::sqrt(5.0)) / 2;
        std::vector<Point> twelve;
        add_rounds(twelve, 1, golden);
        std::vector<Point> twenty = cube_corners();
        add_rounds(twenty, 1 / golden, golden);
        return std::array<Mesh, KINDS>{
            regular({{1, 1, 1}, {1, -1, -1}, {-1, 1, -1}, {-1, -1, 1}}),
            regular(cube_corners()),
            regular({{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}}),
            regular(std::move(twelve)),
            regular(std::move(twenty)),
            globe(),
            ring(),
        };
    }();
    return all.at(static_cast<std::size_t>(kind));
}

Wireframes::Wireframes(std::uint32_t seed) : random_(seed) {
    deal();
}

double Wireframes::lot(double from, double to) {
    return from + (to - from) * (static_cast<double>(random_()) / 4294967296.0);
}

double Wireframes::either_way(double from, double to) {
    const double size = lot(from, to);
    return lot(0, 1) < 0.5 ? -size : size;
}

void Wireframes::set_off(Solid& s) {
    s.speed = {either_way(0.12, 0.45), either_way(0.12, 0.45), either_way(0.08, 0.3)};
    s.spin = {either_way(0.4, 1.8), either_way(0.4, 1.8), either_way(0, 0.8)};
}

void Wireframes::deal() {
    solids_.resize(static_cast<std::size_t>(lot(FEWEST, MOST + 1)));
    const auto first = static_cast<std::size_t>(lot(0, KINDS));
    const auto apart = static_cast<std::size_t>(lot(1, KINDS));  // KINDS is a prime: no kind comes twice
    double side = either_way(1, 1);
    for (std::size_t i = 0; i < solids_.size(); ++i) {
        Solid& s = solids_[i];
        s.kind = static_cast<Kind>((first + i * apart) % static_cast<std::size_t>(KINDS));
        s.at = {side * lot(0.35, 0.9), lot(-0.8, 0.8), lot(0, 1)};  // beside the dancer at first, left and right in turn
        side = -side;
        s.angle = {lot(0, 2 * kPi), lot(0, 2 * kPi), lot(0, 2 * kPi)};
        s.radius = lot(0.16, 0.27);
        s.colour = i;
        set_off(s);
    }
}

void Wireframes::kick() {
    set_off(solids_.at(static_cast<std::size_t>(lot(0, static_cast<double>(solids_.size())))));
}

void Wireframes::step(double seconds, double beat) {
    for (Solid& s : solids_) {
        for (std::size_t i = 0; i < 3; ++i) {
            const double least = i == 2 ? 0 : -1;
            s.at[i] += s.speed[i] * seconds;
            if (s.at[i] < least || s.at[i] > 1) {
                s.at[i] = std::clamp(s.at[i], least, 1.0);
                s.speed[i] = s.at[i] < 0.5 ? std::abs(s.speed[i]) : -std::abs(s.speed[i]);
            }
            s.angle[i] = std::fmod(s.angle[i] + s.spin[i] * seconds * (1 + 2 * beat), 2 * kPi);
        }
    }
}

void Wireframes::paint(QPainter& p, const QSizeF& size, double beat, const std::array<QColor, 3>& colours) const {
    std::vector<const Solid*> order;
    for (const Solid& s : solids_) {
        order.push_back(&s);
    }
    std::sort(order.begin(), order.end(), [](const Solid* a, const Solid* b) { return a->at[2] > b->at[2]; });
    p.save();
    std::vector<Point> seen;
    for (const Solid* s : order) {
        const double near = 1 / (1 + s->at[2]);  // half as big when far
        // a narrow picture gets smaller ones, so they never fill it
        const double radius = s->radius * std::min(size.height(), size.width() * 0.7) * near * (1 + 0.25 * beat);
        const QPointF middle((1 + s->at[0]) / 2 * size.width(), (1 + s->at[1]) / 2 * size.height());
        const Mesh& m = mesh(s->kind);
        seen.clear();
        for (Point c : m.points) {
            turn(c[1], c[2], s->angle[0]);
            turn(c[0], c[2], s->angle[1]);
            turn(c[0], c[1], s->angle[2]);
            const double pull = 3 / (3 + c[2]);  // its own perspective: the back is smaller
            seen.push_back({middle.x() + c[0] * radius * pull, middle.y() + c[1] * radius * pull, c[2]});
        }
        QColor colour = colours.at(s->colour % colours.size());
        for (const auto& [from, to] : m.lines) {
            const Point& a = seen[static_cast<std::size_t>(from)];
            const Point& b = seen[static_cast<std::size_t>(to)];
            const double back = std::clamp((a[2] + b[2]) / 4 + 0.5, 0.0, 1.0);  // 0 at the front
            colour.setAlphaF(static_cast<float>((1 - 0.65 * back) * (0.6 + 0.4 * near)));
            p.setPen(QPen(colour, back < 0.5 && near > 0.65 ? 2 : 1));
            p.drawLine(QLineF(a[0], a[1], b[0], b[1]));
        }
    }
    p.restore();
}

}  // namespace fileem::ui
