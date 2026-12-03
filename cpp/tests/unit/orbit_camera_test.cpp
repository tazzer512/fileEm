// The 3D view's camera (C++ only): fitting, turning, zooming towards the cursor and panning.
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <cmath>
#include <numbers>

#include "core/orbit_camera.h"

using namespace fileem;
using Catch::Approx;

namespace {

constexpr double W = 800, H = 600;

bool inside(const orbit::Projected& p) {
    return p.in_front && p.x >= 0 && p.x <= W && p.y >= 0 && p.y <= H;
}

}  // namespace

TEST_CASE("the starting view shows the whole model, its centre in the middle, from the front, right and above", "[3d]") {
    const orbit::Camera c = orbit::fitted(10);
    const auto centre = orbit::project(c, {0, 0, 0}, W, H);
    CHECK(centre.x == Approx(W / 2));
    CHECK(centre.y == Approx(H / 2));
    // every corner of a box inside the bounding sphere is in sight, also in a tall narrow view
    const double s = 10 / std::sqrt(3.0);
    for (double x : {-s, s}) {
        for (double y : {-s, s}) {
            for (double z : {-s, s}) {
                CHECK(inside(orbit::project(c, {x, y, z}, W, H)));
                const auto tall = orbit::project(c, {x, y, z}, 200, 900);
                CHECK((tall.in_front && tall.x >= 0 && tall.x <= 200 && tall.y >= 0 && tall.y <= 900));
            }
        }
    }
    const auto eye = orbit::eye_direction(c);
    CHECK(eye[0] > 0);  // right
    CHECK(eye[1] < 0);  // front
    CHECK(eye[2] > 0);  // above
    // up is up: a point above the centre shows above it
    CHECK(orbit::project(c, {0, 0, 5}, W, H).y < H / 2);
}

TEST_CASE("dragging turns the model with the mouse and never over the top", "[3d]") {
    orbit::Camera c = orbit::fitted(10);
    const double right_before = orbit::project(c, {0, -5, 0}, W, H).x;  // a point on the front
    orbit::rotate(c, 40, 0);
    CHECK(orbit::project(c, {0, -5, 0}, W, H).x > right_before);  // the front moved right with the drag

    orbit::Camera d = orbit::fitted(10);
    const double pitch = d.pitch;
    orbit::rotate(d, 0, 30);  // down: the top tilts towards the viewer, the eye goes up
    CHECK(d.pitch > pitch);
    orbit::rotate(d, 0, 100000);
    CHECK(d.pitch == Approx(orbit::MAX_PITCH_DEGREES * std::acos(-1.0) / 180));
    CHECK(inside(orbit::project(d, {0, 0, 0}, W, H)));  // still a defined view straight from above
    orbit::rotate(d, 0, -200000);
    CHECK(d.pitch == Approx(-orbit::MAX_PITCH_DEGREES * std::acos(-1.0) / 180));

    // the buttons: a turn to the right is a drag to the right; eight eighths come back round
    orbit::Camera t = orbit::fitted(10);
    const double yaw = t.yaw;
    orbit::turn(t, 45);
    CHECK(orbit::project(t, {0, -5, 0}, W, H).x > right_before);
    for (int i = 0; i < 7; ++i) {
        orbit::turn(t, 45);
    }
    CHECK(t.yaw == Approx(yaw).margin(1e-9));
}

TEST_CASE("the wheel zooms towards the point under the cursor, within limits", "[3d]") {
    orbit::Camera c = orbit::fitted(10);
    const double far = orbit::distance(c, W / H);
    // the target's plane under the cursor stays under it
    const auto at = [&](const orbit::Camera& cam) { return orbit::project(cam, {0, 0, 0}, W, H); };
    orbit::zoom_at(c, 2, W / 2, H / 2, W, H);
    CHECK(orbit::distance(c, W / H) == Approx(far / 2));
    CHECK(at(c).x == Approx(W / 2));  // zooming at the middle keeps the middle

    orbit::Camera k = orbit::fitted(10);
    // a point of the target's plane that shows at (600, 150)
    const double hh = orbit::distance(k, W / H) * std::tan(orbit::FOV_Y_DEGREES * std::acos(-1.0) / 360);
    const double ox = (2 * 600 / W - 1) * hh * (W / H), oy = (1 - 2 * 150 / H) * hh;
    const auto e = orbit::eye_direction(k);
    // the view's right and up in the world
    const std::array<double, 3> right = [&] {
        const double n = std::hypot(e[0], e[1]);
        return std::array<double, 3>{-e[1] / n, e[0] / n, 0};
    }();
    const std::array<double, 3> up = {e[1] * right[2] - e[2] * right[1], e[2] * right[0] - e[0] * right[2],
                                      e[0] * right[1] - e[1] * right[0]};
    const orbit::Vec3 point = {right[0] * ox + up[0] * oy, right[1] * ox + up[1] * oy, right[2] * ox + up[2] * oy};
    REQUIRE(orbit::project(k, point, W, H).x == Approx(600));
    orbit::zoom_at(k, 3, 600, 150, W, H);
    CHECK(orbit::project(k, point, W, H).x == Approx(600));
    CHECK(orbit::project(k, point, W, H).y == Approx(150));

    orbit::Camera z = orbit::fitted(10);
    orbit::zoom_at(z, 1e9, 0, 0, W, H);
    CHECK(z.zoom == orbit::MAX_ZOOM);
    orbit::zoom_at(z, 1e-12, 0, 0, W, H);
    CHECK(z.zoom == orbit::MIN_ZOOM);
    orbit::zoom_at(z, 0, 0, 0, W, H);  // nonsense is ignored
    orbit::zoom_at(z, 2, 0, 0, 0, 0);
    CHECK(z.zoom == orbit::MIN_ZOOM);
}

TEST_CASE("panning moves the model with the mouse, also after zooming in", "[3d]") {
    for (const double zoom : {1.0, 8.0}) {
        orbit::Camera c = orbit::fitted(10);
        orbit::zoom_at(c, zoom, W / 2, H / 2, W, H);
        const auto before = orbit::project(c, {0, 0, 0}, W, H);
        orbit::pan(c, 50, -30, W, H);
        const auto after = orbit::project(c, {0, 0, 0}, W, H);
        CHECK(after.x == Approx(before.x + 50));
        CHECK(after.y == Approx(before.y - 30));
    }
    orbit::Camera c = orbit::fitted(10);
    orbit::pan(c, 10, 10, 0, 0);  // no view: nothing moves
    CHECK(c.target == orbit::Vec3{0, 0, 0});
}

TEST_CASE("a model without a size still gives a usable view", "[3d]") {
    const orbit::Camera c = orbit::fitted(0);
    CHECK(c.radius == 1);
    const auto p = orbit::project(c, {0, 0, 0}, W, H);
    CHECK(p.in_front);
    CHECK(std::isfinite(orbit::projection_matrix(c, 0)[0]));
}

TEST_CASE("tilting stays off the top, and the standard views look along the axes at the whole model", "[orbit]") {
    orbit::Camera c = orbit::fitted(2);
    const double before = c.pitch;
    orbit::tilt(c, 10);
    CHECK(c.pitch > before);
    orbit::tilt(c, 1000);
    CHECK(c.pitch <= orbit::MAX_PITCH_DEGREES * std::numbers::pi / 180 + 1e-12);
    orbit::tilt(c, -5000);
    CHECK(c.pitch >= -orbit::MAX_PITCH_DEGREES * std::numbers::pi / 180 - 1e-12);

    const auto dir = [&](orbit::View v) {
        c.zoom = 3;
        c.target = {1, 1, 1};
        orbit::look_from(c, v);
        CHECK(c.zoom == 1);
        CHECK(c.target == orbit::Vec3{0, 0, 0});
        return orbit::eye_direction(c);
    };
    const auto near = [](const orbit::Vec3& a, const orbit::Vec3& b) {
        return std::abs(a[0] - b[0]) < 0.02 && std::abs(a[1] - b[1]) < 0.02 && std::abs(a[2] - b[2]) < 0.02;
    };
    CHECK(near(dir(orbit::View::Front), {0, -1, 0}));
    CHECK(near(dir(orbit::View::Back), {0, 1, 0}));
    CHECK(near(dir(orbit::View::Left), {-1, 0, 0}));
    CHECK(near(dir(orbit::View::Right), {1, 0, 0}));
    CHECK(near(dir(orbit::View::Top), {0, 0, 1}));
    CHECK(near(dir(orbit::View::Bottom), {0, 0, -1}));
}
