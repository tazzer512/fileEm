#pragma once
// The demo scene's wireframes: solids of lines (cubes, globes, rings, ...) that fly about in space, spin and bounce off
// the edges. Which ones, where and how they go is drawn by lot. They move only by step(), as the scene does.

#include <QColor>
#include <QPainter>
#include <QSizeF>
#include <array>
#include <cstdint>
#include <random>
#include <span>
#include <utility>
#include <vector>

namespace fileem::ui {

class Wireframes {
public:
    using Point = std::array<double, 3>;
    struct Mesh {
        std::vector<Point> points;  // at most 1 from the middle
        std::vector<std::pair<int, int>> lines;
    };
    enum class Kind { Tetrahedron, Cube, Octahedron, Icosahedron, Dodecahedron, Globe, Ring };
    static constexpr int KINDS = 7;
    static const Mesh& mesh(Kind kind);

    static constexpr int FEWEST = 3;
    static constexpr int MOST = 5;

    explicit Wireframes(std::uint32_t seed);

    /// Other solids, all by lot.
    void deal();
    /// One of them, by lot, goes another way.
    void kick();
    /// `seconds` later; at a beat (1, then fading to 0) they turn faster and swell.
    void step(double seconds, double beat);
    /// In `size`, the far ones first; each solid takes one of `colours`, its lines at the back fainter.
    void paint(QPainter& p, const QSizeF& size, double beat, const std::array<QColor, 3>& colours) const;

    struct Solid {
        Kind kind = Kind::Cube;
        Point at{};     // x and y from -1 to 1 across the picture, z the depth: 0 near, 1 far
        Point speed{};  // a second
        Point angle{};
        Point spin{};
        double radius = 0;  // in parts of the picture's height, when near
        std::size_t colour = 0;
    };
    /// For tests.
    std::span<const Solid> solids() const { return solids_; }

private:
    double lot(double from, double to);
    /// The same, with either sign.
    double either_way(double from, double to);
    void set_off(Solid& s);

    std::mt19937 random_;
    std::vector<Solid> solids_;
};

}  // namespace fileem::ui
