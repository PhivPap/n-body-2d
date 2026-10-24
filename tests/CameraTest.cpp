#include <cmath>
#include <numbers>

#include "Camera/Projection.hpp"
#include "Check.hpp"
#include "Logger/Logger.hpp"
#include "ViewPort/ViewPort.hpp"

using Vec = Projection::Vec;

// Checks that vectors a and b are within `tolerance` of each other
#define CHECK_VEC(a, b, tolerance) CHECK_NEAR(((a) - (b)).length(), 0.0, (tolerance))


namespace {
constexpr double PI = std::numbers::pi;
constexpr sf::Vector2<double> WINDOW(1600.0, 900.0);

// A camera at `eye` looking along +y, z up the window: right = +x, down = -z
Projection looking_along_y(Projection::Kind kind, Vec eye, double scale, double near_m = 1.0) {
    return {.kind = kind, .eye = eye, .right = {1.0, 0.0, 0.0}, .down = {0.0, 0.0, -1.0},
            .forward = {0.0, 1.0, 0.0}, .scale = scale, .axis_px = WINDOW / 2.0,
            .near_m = near_m, .reference_scale = scale};
}

// The view's top view: its window positions are a body's x and y less the window's top-left
// corner's, in pixels, whatever its z
void test_top_view() {
    ViewPort vp({1600.f, 900.f}, 2e8);  // 2e8 m per pixel, centred on the origin
    vp.zoom(ViewPort::Zoom::IN, {400.f, 300.f});
    vp.pan({37.f, -12.f});
    vp.pan_coords({3e9, -7e9});
    const Projection projection = vp.projection();
    const sf::Rect<double> rect = vp.get_rect();
    const double ppm = vp.get_window_res().x / rect.size.x;
    CHECK(projection.kind == Projection::Kind::ORTHOGRAPHIC);
    CHECK(projection.reference_scale == projection.scale);
    CHECK_NEAR(projection.scale, ppm, 1e-12 * ppm);
    // Looking along +z from below, as the window shows the x-y plane: right x down = forward
    CHECK(projection.right.cross(projection.down) == projection.forward);
    CHECK(projection.forward == Vec(0.0, 0.0, 1.0));
    for (const Vec world : {Vec(1.2e11, -3.4e10, 0.0), Vec(-5e9, 2e9, 7e11), Vec(rect.position.x,
                                    rect.position.y, -1e12)}) {
        const Vec window = projection.to_window(world);
        // The arithmetic of the 2D view, exactly: (x - corner) times the scale
        CHECK(window.x == (world.x - rect.position.x) * projection.scale);
        CHECK(window.y == (world.y - rect.position.y) * projection.scale);
        CHECK(window.z == world.z);
        CHECK(projection.in_front(world) && projection.scale_at(world) == projection.scale);
    }
}

void test_orthographic() {
    const Projection projection =
            looking_along_y(Projection::Kind::ORTHOGRAPHIC, {10.0, -50.0, 20.0}, 4.0);
    CHECK_VEC(projection.camera_offset({1.0, 2.0, 3.0}), Vec(1.0, -3.0, 2.0), 1e-15);
    CHECK_VEC(projection.to_camera({11.0, -48.0, 23.0}), Vec(1.0, -3.0, 2.0), 1e-15);
    // Every depth alike, behind the eye too
    for (const double y : {-1e6, -50.0, 0.0, 1e6}) {
        const Vec window = projection.to_window({12.0, y, 19.0});
        CHECK_NEAR(window.x, 800.0 + 2.0 * 4.0, 1e-9);
        CHECK_NEAR(window.y, 450.0 + 1.0 * 4.0, 1e-9);
        CHECK_NEAR(window.z, y + 50.0, 1e-9);
        CHECK(projection.in_front({12.0, y, 19.0}));
        CHECK(projection.scale_at({12.0, y, 19.0}) == 4.0);
    }
}

void test_perspective() {
    const double focal_px = 1000.0;
    const Projection projection =
            looking_along_y(Projection::Kind::PERSPECTIVE, {0.0, 0.0, 0.0}, focal_px, 0.5);
    // On the view axis, and off it in proportion to the depth
    CHECK_VEC(projection.to_window({0.0, 7.0, 0.0}), Vec(800.0, 450.0, 7.0), 1e-12);
    CHECK_VEC(projection.to_window({2.0, 4.0, 1.0}), Vec(800.0 + 500.0, 450.0 - 250.0, 4.0),
            1e-9);
    CHECK_VEC(projection.to_window({-4.0, 8.0, -2.0}), Vec(800.0 - 500.0, 450.0 + 250.0, 8.0),
            1e-9);
    // In front of the near plane only
    CHECK(projection.in_front({3.0, 0.5, 2.0}) && projection.in_front({0.0, 1e9, 0.0}));
    CHECK(!projection.in_front({0.0, 0.49, 0.0}) && !projection.in_front({0.0, -3.0, 0.0}));
    // The scale at a depth, and at the near depth closer in
    CHECK_NEAR(projection.scale_at({5.0, 4.0, -3.0}), 250.0, 1e-12);
    CHECK(projection.scale_at({0.0, 0.1, 0.0}) == 2000.0);
    CHECK(projection.scale_at({0.0, -10.0, 0.0}) == 2000.0);

    // A camera turned around a target: from the azimuth `yaw` and the elevation `pitch`, right
    // from the yaw alone and down = forward x right, so that right x down = forward
    for (const auto [yaw, pitch] : {std::pair(0.3, 0.4), std::pair(-2.0, -1.2),
                 std::pair(-PI / 2.0, PI / 2.0), std::pair(1.0, 0.0)}) {
        const Vec target(1e11, -2e11, 3e10);
        const double distance = 4e11;
        const Vec eye = target
                        + distance
                                  * Vec(std::cos(pitch) * std::cos(yaw),
                                          std::cos(pitch) * std::sin(yaw), std::sin(pitch));
        const Vec forward = (target - eye) / distance, right(-std::sin(yaw), std::cos(yaw), 0.0);
        const Projection turned = {.kind = Projection::Kind::PERSPECTIVE, .eye = eye,
                .right = right, .down = forward.cross(right), .forward = forward,
                .scale = focal_px, .axis_px = WINDOW / 2.0, .near_m = 1e-3 * distance,
                .reference_scale = focal_px / distance};
        CHECK_VEC(turned.right.cross(turned.down), turned.forward, 1e-15);
        CHECK_VEC(turned.to_window(target), Vec(800.0, 450.0, distance), 1e-3);
        // A step to the right of the target, and one down the window, at its depth
        CHECK_VEC(turned.to_window(target + 1e9 * right),
                Vec(800.0 + 1e9 * turned.reference_scale, 450.0, distance), 1e-3);
        CHECK_VEC(turned.to_window(target + 1e9 * turned.down),
                Vec(800.0, 450.0 + 1e9 * turned.reference_scale, distance), 1e-3);
    }
}

// Spheres against the window's edges grown by a margin, and the near plane
void test_frustum() {
    const double margin = 10.0;
    const Projection ortho = looking_along_y(Projection::Kind::ORTHOGRAPHIC, {}, 2.0);
    const Frustum box(ortho, WINDOW, margin);
    // Camera coordinates: the window spans x in [-405, 405] and y in [-230, 230], any depth
    CHECK(box.contains({0.0, 0.0, -1e9}, 100.0) && box.reaches({0.0, 0.0, 1e9}, 1.0));
    // A sphere of radius 5 reaching 1 m over an edge, and one 1 m short of it
    CHECK(box.reaches({-409.0, 0.0, 0.0}, 5.0) && !box.reaches({-411.0, 0.0, 0.0}, 5.0));
    CHECK(box.reaches({409.0, 0.0, 0.0}, 5.0) && !box.reaches({411.0, 0.0, 0.0}, 5.0));
    CHECK(box.reaches({0.0, -234.0, 0.0}, 5.0) && !box.reaches({0.0, -236.0, 0.0}, 5.0));
    CHECK(box.reaches({0.0, 234.0, 0.0}, 5.0) && !box.reaches({0.0, 236.0, 0.0}, 5.0));
    CHECK(box.contains({0.0, 224.0, 0.0}, 5.0) && !box.contains({0.0, 226.0, 0.0}, 5.0));

    const double focal_px = 450.0;  // a 90 degree vertical field of view
    const Projection perspective =
            looking_along_y(Projection::Kind::PERSPECTIVE, {}, focal_px, 1.0);
    const Frustum frustum(perspective, WINDOW, 0.0);
    CHECK(frustum.contains({0.0, 0.0, 100.0}, 50.0));
    // Behind the near plane, across it, and around the eye
    CHECK(!frustum.reaches({0.0, 0.0, 0.5}, 0.4) && !frustum.reaches({0.0, 0.0, -10.0}, 5.0));
    CHECK(frustum.reaches({0.0, 0.0, 0.5}, 0.6) && !frustum.contains({0.0, 0.0, 0.5}, 0.6));
    CHECK(frustum.reaches({}, 2.0) && !frustum.contains({}, 2.0));
    // Beside the window: its top and bottom edges are 45 degrees off the axis, so a sphere centred
    // on one is cut by it, and one far beyond it is out
    CHECK(frustum.reaches({0.0, 100.0, 100.0}, 1.0) && !frustum.contains({0.0, 100.0, 100.0}, 1.0));
    CHECK(!frustum.reaches({0.0, 100.0 + 2.0, 100.0}, 1.0));
    CHECK(!frustum.reaches({0.0, -100.0 - 2.0, 100.0}, 1.0));
    // The right edge: x / depth = 800 / 450
    CHECK(frustum.reaches({800.0 / 450.0 * 90.0, 0.0, 90.0}, 0.1));
    CHECK(!frustum.reaches({800.0 / 450.0 * 90.0 + 1.0, 0.0, 90.0}, 0.1));
    CHECK(!frustum.reaches({-800.0 / 450.0 * 90.0 - 1.0, 0.0, 90.0}, 0.1));
}
}  // namespace


int main() {
    Log::verbosity = Log::Verbosity::WARNING;
    test_top_view();
    test_orthographic();
    test_perspective();
    test_frustum();
    return Check::result();
}
