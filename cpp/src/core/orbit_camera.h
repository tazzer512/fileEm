#pragma once
// The 3D view's camera (C++ only): it orbits a point (the target) on a sphere, Z up as in 3MF, with a perspective
// projection. Dragging turns it (yaw about Z, pitch up and down, never over the top), the wheel moves it nearer
// towards the point under the cursor, and panning moves the target in the view's plane. No Qt: the matrices are
// column-major floats in OpenGL's clip space (the view corrects them for its graphics API).

#include <array>

namespace fileem::orbit {

/// A 4x4 matrix, column-major (element [column * 4 + row]).
using Mat4 = std::array<float, 16>;
using Vec3 = std::array<double, 3>;

/// The vertical field of view, in degrees.
inline constexpr double FOV_Y_DEGREES = 30;
/// How much one pixel of dragging turns the view, in radians.
inline constexpr double RADIANS_PER_PIXEL = 0.008;
/// The pitch stays this far from straight up or down (degrees), so "up" stays defined.
inline constexpr double MAX_PITCH_DEGREES = 89;
/// Zoom 1 shows the whole model; these are the limits.
inline constexpr double MIN_ZOOM = 0.2;
inline constexpr double MAX_ZOOM = 500;

struct Camera {
    double yaw = 0;    // radians about Z; 0 looks from the front (-Y) towards +Y
    double pitch = 0;  // radians above the XY plane
    double zoom = 1;   // 1: the model's bounding sphere fits the view
    Vec3 target{};     // the point the camera orbits and looks at
    double radius = 1; // the model's bounding sphere, around the origin
};

/// The starting view of a model whose bounding sphere has `radius`: from the front, the right and above (like the
/// shaded picture), the whole model in sight.
Camera fitted(double radius);

/// Turns by a drag of (dx, dy) pixels: right turns the model to the right, down tilts its top towards the viewer.
void rotate(Camera& camera, double dx, double dy);
/// Turns about the vertical axis by `degrees` (positive: the model turns to the right, as a drag to the right).
void turn(Camera& camera, double degrees);
/// Tilts by `degrees` (positive: the model's top comes towards the viewer, as a drag down), never over the top.
void tilt(Camera& camera, double degrees);
/// The standard views: looking from the front (-Y), back, left (-X), right, top (+Z) or bottom, the whole model in
/// sight (the target back on the model's centre, zoom 1).
enum class View { Front, Back, Left, Right, Top, Bottom };
void look_from(Camera& camera, View view);
/// Moves the view so what was under the cursor follows a drag of (dx, dy) pixels in a `width` x `height` view.
void pan(Camera& camera, double dx, double dy, double width, double height);
/// Zooms by `factor` (above 1: nearer) keeping the point of the target's plane under (x, y) in its place.
void zoom_at(Camera& camera, double factor, double x, double y, double width, double height);

/// From the target towards the eye (unit length).
Vec3 eye_direction(const Camera& camera);
/// The camera's distance from the target in a view of this aspect ratio (width / height).
double distance(const Camera& camera, double aspect);
Vec3 eye(const Camera& camera, double aspect);

Mat4 view_matrix(const Camera& camera, double aspect);
/// Perspective, with near and far planes around the bounding sphere (depth -1..1, Y up: OpenGL's conventions).
Mat4 projection_matrix(const Camera& camera, double aspect);
Mat4 multiply(const Mat4& a, const Mat4& b);

/// Where a point shows in a `width` x `height` view: pixels from the top left, and whether it is in front of the
/// camera (for tests and picking).
struct Projected {
    double x = 0;
    double y = 0;
    bool in_front = false;
};
Projected project(const Camera& camera, const Vec3& point, double width, double height);

}  // namespace fileem::orbit
