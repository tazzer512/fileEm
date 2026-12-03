#include "core/orbit_camera.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace fileem::orbit {

namespace {

constexpr double DEG = std::numbers::pi / 180;

Vec3 cross(const Vec3& a, const Vec3& b) {
    return {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
}

double dot(const Vec3& a, const Vec3& b) {
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

Vec3 normalized(const Vec3& v) {
    const double n = std::sqrt(dot(v, v));
    return n > 0 ? Vec3{v[0] / n, v[1] / n, v[2] / n} : Vec3{0, 0, 1};
}

double half_fov_y() {
    return FOV_Y_DEGREES * DEG / 2;
}

double safe_aspect(double aspect) {
    return aspect > 0 && std::isfinite(aspect) ? aspect : 1;
}

/// The view's right and up directions in the world (the camera never looks straight up or down: pitch < 90°).
struct Axes {
    Vec3 right, up;
};
Axes axes(const Camera& c) {
    const Vec3 back = eye_direction(c);  // towards the eye
    const Vec3 right = normalized(cross({0, 0, 1}, back));
    return {right, cross(back, right)};
}

/// Half the height of the view at the target's distance, in model units.
double half_height(const Camera& c, double aspect) {
    return distance(c, aspect) * std::tan(half_fov_y());
}

}  // namespace

Camera fitted(double radius) {
    Camera c;
    c.radius = radius > 0 && std::isfinite(radius) ? radius : 1;
    // the shaded picture's eye: (0.62, -1, 0.78), from the front, the right and above
    c.yaw = std::atan2(0.62, 1.0);
    c.pitch = std::atan2(0.78, std::hypot(0.62, 1.0));
    return c;
}

void rotate(Camera& c, double dx, double dy) {
    c.yaw = std::remainder(c.yaw - dx * RADIANS_PER_PIXEL, 2 * std::numbers::pi);
    const double limit = MAX_PITCH_DEGREES * DEG;
    c.pitch = std::clamp(c.pitch + dy * RADIANS_PER_PIXEL, -limit, limit);
}

void turn(Camera& c, double degrees) {
    c.yaw = std::remainder(c.yaw - degrees * DEG, 2 * std::numbers::pi);
}

void tilt(Camera& c, double degrees) {
    const double limit = MAX_PITCH_DEGREES * DEG;
    c.pitch = std::clamp(c.pitch + degrees * DEG, -limit, limit);
}

void look_from(Camera& c, View view) {
    const double pi = std::numbers::pi;
    const double top = MAX_PITCH_DEGREES * DEG;
    switch (view) {
        case View::Front:
            c.yaw = 0, c.pitch = 0;
            break;
        case View::Back:
            c.yaw = pi, c.pitch = 0;
            break;
        case View::Left:
            c.yaw = -pi / 2, c.pitch = 0;
            break;
        case View::Right:
            c.yaw = pi / 2, c.pitch = 0;
            break;
        case View::Top:
            c.yaw = 0, c.pitch = top;
            break;
        case View::Bottom:
            c.yaw = 0, c.pitch = -top;
            break;
    }
    c.zoom = 1;
    c.target = {0, 0, 0};
}

void pan(Camera& c, double dx, double dy, double width, double height) {
    if (!(height > 0) || !(width > 0)) {
        return;
    }
    const double per_pixel = 2 * half_height(c, width / height) / height;
    const Axes a = axes(c);
    for (std::size_t k = 0; k < 3; ++k) {
        c.target[k] += (-dx * a.right[k] + dy * a.up[k]) * per_pixel;  // the scene follows the mouse
    }
}

void zoom_at(Camera& c, double factor, double x, double y, double width, double height) {
    if (!(factor > 0) || !(width > 0) || !(height > 0)) {
        return;
    }
    const double aspect = width / height;
    const double before = distance(c, aspect);
    c.zoom = std::clamp(c.zoom * factor, MIN_ZOOM, MAX_ZOOM);
    const double after = distance(c, aspect);
    // the cursor's point on the target's plane stays: the target moves towards it as the view narrows
    const double hh = before * std::tan(half_fov_y());
    const double ox = (2 * x / width - 1) * hh * aspect;
    const double oy = (1 - 2 * y / height) * hh;
    const double keep = 1 - after / before;
    const Axes a = axes(c);
    for (std::size_t k = 0; k < 3; ++k) {
        c.target[k] += (a.right[k] * ox + a.up[k] * oy) * keep;
    }
}

Vec3 eye_direction(const Camera& c) {
    return {std::cos(c.pitch) * std::sin(c.yaw), -std::cos(c.pitch) * std::cos(c.yaw), std::sin(c.pitch)};
}

double distance(const Camera& c, double aspect) {
    aspect = safe_aspect(aspect);
    // the narrower of the two fields of view decides what fits
    const double half_x = std::atan(std::tan(half_fov_y()) * aspect);
    const double fit = c.radius / std::sin(std::min(half_fov_y(), half_x));
    return fit / c.zoom;
}

Vec3 eye(const Camera& c, double aspect) {
    const Vec3 d = eye_direction(c);
    const double r = distance(c, aspect);
    return {c.target[0] + d[0] * r, c.target[1] + d[1] * r, c.target[2] + d[2] * r};
}

Mat4 view_matrix(const Camera& c, double aspect) {
    const Vec3 e = eye(c, aspect);
    const Vec3 back = eye_direction(c);
    const Axes a = axes(c);
    Mat4 m{};
    for (int k = 0; k < 3; ++k) {
        m[k * 4 + 0] = static_cast<float>(a.right[static_cast<std::size_t>(k)]);
        m[k * 4 + 1] = static_cast<float>(a.up[static_cast<std::size_t>(k)]);
        m[k * 4 + 2] = static_cast<float>(back[static_cast<std::size_t>(k)]);
    }
    m[12] = static_cast<float>(-dot(a.right, e));
    m[13] = static_cast<float>(-dot(a.up, e));
    m[14] = static_cast<float>(-dot(back, e));
    m[15] = 1;
    return m;
}

Mat4 projection_matrix(const Camera& c, double aspect) {
    aspect = safe_aspect(aspect);
    // near and far hug the bounding sphere (seen from the eye), so the depth buffer's precision goes to the model
    const Vec3 e = eye(c, aspect);
    const double from_centre = std::sqrt(dot(e, e));
    const double r = c.radius * 1.05;
    const double far_plane = from_centre + r;
    const double near_plane = std::max(from_centre - r, far_plane * 1e-4);
    const double f = 1 / std::tan(half_fov_y());
    Mat4 m{};
    m[0] = static_cast<float>(f / aspect);
    m[5] = static_cast<float>(f);
    m[10] = static_cast<float>((far_plane + near_plane) / (near_plane - far_plane));
    m[11] = -1;
    m[14] = static_cast<float>(2 * far_plane * near_plane / (near_plane - far_plane));
    return m;
}

Mat4 multiply(const Mat4& a, const Mat4& b) {
    Mat4 m{};
    for (int col = 0; col < 4; ++col) {
        for (int row = 0; row < 4; ++row) {
            float sum = 0;
            for (int k = 0; k < 4; ++k) {
                sum += a[static_cast<std::size_t>(k * 4 + row)] * b[static_cast<std::size_t>(col * 4 + k)];
            }
            m[static_cast<std::size_t>(col * 4 + row)] = sum;
        }
    }
    return m;
}

Projected project(const Camera& c, const Vec3& point, double width, double height) {
    const double aspect = height > 0 ? width / height : 1;
    const Mat4 m = multiply(projection_matrix(c, aspect), view_matrix(c, aspect));
    std::array<double, 4> clip{};
    for (std::size_t row = 0; row < 4; ++row) {
        clip[row] = m[row] * point[0] + m[4 + row] * point[1] + m[8 + row] * point[2] + m[12 + row];
    }
    Projected p;
    p.in_front = clip[3] > 0;
    if (clip[3] == 0) {
        return p;
    }
    p.x = (clip[0] / clip[3] + 1) / 2 * width;
    p.y = (1 - clip[1] / clip[3]) / 2 * height;
    return p;
}

}  // namespace fileem::orbit
