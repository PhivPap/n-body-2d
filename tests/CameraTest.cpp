#include <algorithm>
#include <chrono>
#include <cmath>
#include <limits>
#include <numbers>
#include <vector>

#include "Camera/Camera.hpp"
#include "Camera/Motion.hpp"
#include "Camera/Projection.hpp"
#include "Check.hpp"
#include "Constants/Constants.hpp"
#include "Logger/Logger.hpp"

using Vec = Projection::Vec;
using Kind = Projection::Kind;

// Checks that vectors a and b are within `tolerance` of each other
#define CHECK_VEC(a, b, tolerance) CHECK_NEAR(((a) - (b)).length(), 0.0, (tolerance))


namespace {
constexpr double PI = std::numbers::pi;
constexpr double DEG = PI / 180.0;
constexpr sf::Vector2<double> WINDOW(1600.0, 900.0);
constexpr Kind KINDS[] = {Kind::PERSPECTIVE, Kind::ORTHOGRAPHIC};

// A camera at `eye` looking along +y, z up the window: right = +x, down = -z
Projection looking_along_y(Projection::Kind kind, Vec eye, double scale, double near_m = 1.0) {
    return {.kind = kind, .eye = eye, .right = {1.0, 0.0, 0.0}, .down = {0.0, 0.0, -1.0},
            .forward = {0.0, 1.0, 0.0}, .scale = scale, .axis_px = WINDOW / 2.0,
            .near_m = near_m, .reference_scale = scale};
}

Camera::View view(Kind kind, Vec target, double distance, double yaw_deg, double pitch_deg,
        double fov_deg = 45.0) {
    return {.kind = kind, .target = target, .distance_m = distance, .yaw_rad = yaw_deg * DEG,
            .pitch_rad = pitch_deg * DEG, .fov_rad = fov_deg * DEG};
}

// The point at the target's depth under a window position
Vec under(const Camera& camera, sf::Vector2<double> window_px) {
    const Projection projection = camera.projection();
    const sf::Vector2<double> offset = window_px - projection.axis_px;
    return camera.view().target
           + (offset.x * projection.right + offset.y * projection.down)
                     / projection.reference_scale;
}

sf::Vector2<double> window_of(const Camera& camera, Vec world) {
    const Vec window = camera.projection().to_window(world);
    return {window.x, window.y};
}

// Cameras in every projection at assorted angles, the poles included
std::vector<Camera> assorted_cameras() {
    std::vector<Camera> cameras;
    for (const Kind kind : KINDS) {
        for (const auto [yaw, pitch] : {std::pair(-90.0, 90.0), std::pair(-90.0, 0.0),
                     std::pair(30.0, 40.0), std::pair(-150.0, -25.0), std::pair(200.0, -90.0)}) {
            cameras.emplace_back(view(kind, {1.5e11, -4e10, 2e9}, 3e9, yaw, pitch), WINDOW);
        }
    }
    return cameras;
}

// Known points through the camera: from above (yaw -90, pitch 90) +x is right and +y up the
// window, the mirror image of a top view from below, and from the -y side (pitch 0) +z is up
void test_camera_projection() {
    const double focal_px = 450.0 / std::tan(22.5 * DEG);
    const Vec target(1e11, 2e11, 3e10);
    const double distance = 1e12, scale = focal_px / distance;
    const Camera above(view(Kind::PERSPECTIVE, target, distance, -90.0, 90.0), WINDOW);
    const Projection projection = above.projection();
    CHECK(projection.origin == Vec());  // world coordinates place the eye to 1e-16 px
    CHECK_VEC(projection.eye_position(), target + Vec(0.0, 0.0, distance), 1e-3);
    CHECK_VEC(projection.forward, Vec(0.0, 0.0, -1.0), 1e-15);
    CHECK_VEC(projection.right, Vec(1.0, 0.0, 0.0), 1e-15);
    CHECK_VEC(projection.down, Vec(0.0, -1.0, 0.0), 1e-15);
    CHECK_NEAR(projection.scale, focal_px, 1e-9);
    CHECK_NEAR(projection.reference_scale, scale, 1e-21);
    CHECK_NEAR(above.target_scale(), scale, 1e-21);
    CHECK(projection.axis_px == WINDOW / 2.0);
    CHECK_NEAR(projection.near_m, Constants::Graphics::CAMERA_NEAR_FRACTION * distance, 1e-3);
    CHECK_VEC(projection.to_window(target), Vec(800.0, 450.0, distance), 1e-3);
    CHECK_VEC(projection.to_window(target + Vec(1e9, 0.0, 0.0)),
            Vec(800.0 + 1e9 * scale, 450.0, distance), 1e-3);
    CHECK_VEC(projection.to_window(target + Vec(0.0, 1e9, 0.0)),
            Vec(800.0, 450.0 - 1e9 * scale, distance), 1e-3);
    // Twice as close, twice as far from the window's centre
    CHECK_VEC(projection.to_window(target + Vec(1e9, -2e9, distance / 2.0)),
            Vec(800.0 + 2e9 * scale, 450.0 + 4e9 * scale, distance / 2.0), 1e-3);

    const Camera side(view(Kind::PERSPECTIVE, target, distance, -90.0, 0.0), WINDOW);
    const Projection from_side = side.projection();
    CHECK_VEC(from_side.eye_position(), target + Vec(0.0, -distance, 0.0), 1e-3);
    CHECK_VEC(from_side.down, Vec(0.0, 0.0, -1.0), 1e-15);
    CHECK_VEC(from_side.to_window(target + Vec(1e9, 0.0, 2e9)),
            Vec(800.0 + 1e9 * scale, 450.0 - 2e9 * scale, distance), 1e-3);
    // From +x (yaw 0): +y is right
    const Camera east(view(Kind::PERSPECTIVE, target, distance, 0.0, 0.0), WINDOW);
    CHECK_VEC(east.projection().to_window(target + Vec(0.0, 1e9, 0.0)),
            Vec(800.0 + 1e9 * scale, 450.0, distance), 1e-3);

    // Orthographic: the same pose and the target's scale at every depth
    const Camera flat(view(Kind::ORTHOGRAPHIC, target, distance, -90.0, 90.0), WINDOW);
    const Projection ortho = flat.projection();
    CHECK_NEAR(ortho.scale, scale, 1e-21);
    CHECK_NEAR(ortho.reference_scale, scale, 1e-21);
    for (const double z : {-3.0 * distance, 0.0, 0.5 * distance, 2.0 * distance}) {
        const Vec window = ortho.to_window(target + Vec(1e9, -2e9, z));
        CHECK_NEAR(window.x, 800.0 + 1e9 * scale, 1e-3);
        CHECK_NEAR(window.y, 450.0 + 2e9 * scale, 1e-3);
    }

    // Every pose has an orthonormal basis with right x down = forward, right from the yaw alone
    for (const Camera& camera : assorted_cameras()) {
        const Projection p = camera.projection();
        CHECK_NEAR(p.right.length(), 1.0, 1e-15);
        CHECK_NEAR(p.down.length(), 1.0, 1e-15);
        CHECK_NEAR(p.right.dot(p.down), 0.0, 1e-15);
        CHECK_VEC(p.right.cross(p.down), p.forward, 1e-15);
        CHECK(p.right.z == 0.0);
        CHECK_VEC(p.eye_position() + camera.view().distance_m * p.forward, camera.view().target,
                1e-4);
    }
}

// Pan: what is under the cursor at the target's depth follows the cursor. Dolly: the point under
// the cursor at the target's depth stays under it, and at the target's depth, and so does what is
// under the cursor nearer to the eye: in perspective the eye moves along the cursor's ray.
void test_pan_and_dolly() {
    for (Camera camera : assorted_cameras()) {
        const sf::Vector2<double> cursor(1210.0, 170.0), drag(-345.0, 123.0);
        const Vec point = under(camera, cursor);
        CHECK_VEC(window_of(camera, point), cursor, 1e-6);
        const double distance = camera.view().distance_m;
        camera.pan(drag);
        CHECK_VEC(window_of(camera, point), cursor + drag, 1e-6);
        CHECK(camera.view().distance_m == distance);
        // Pans of the window's centre keep the eye's direction to the target
        CHECK_VEC(window_of(camera, under(camera, {800.0, 450.0})), sf::Vector2<double>(800, 450),
                1e-9);

        const Vec held = under(camera, cursor);
        const Projection before = camera.projection();
        const Vec nearer = before.kind == Kind::PERSPECTIVE
                                   ? before.eye_position() + 0.6 * (held - before.eye_position())
                                   : held - 0.4 * distance * before.forward;
        CHECK_VEC(window_of(camera, nearer), cursor, 1e-6);
        CHECK(camera.dolly(3.0, cursor));
        CHECK_NEAR(camera.view().distance_m,
                distance * std::pow(Constants::Graphics::ZOOM_FACTOR, -3.0), 1e-6 * distance);
        CHECK_VEC(window_of(camera, held), cursor, 1e-6);
        CHECK_VEC(window_of(camera, nearer), cursor, 1e-6);
        CHECK_NEAR(camera.projection().to_camera(held).z, camera.view().distance_m,
                1e-9 * distance);
        // Back out where it came from
        const Vec target = camera.view().target;
        CHECK(camera.dolly(-1.5, cursor) && camera.dolly(-1.5, cursor));
        CHECK_VEC(window_of(camera, held), cursor, 1e-6);
        CHECK_NEAR(camera.view().distance_m, distance, 1e-9 * distance);
        CHECK(camera.view().target != target);
        // At the window's centre, the target stays
        const Vec centre_target = camera.view().target;
        CHECK(camera.dolly(5.0, WINDOW / 2.0));
        CHECK_VEC(camera.view().target, centre_target, 1e-6);
    }

    // The distance stays within its range: a dolly past it leaves the camera as it was
    using Constants::Graphics::CAMERA_DISTANCE_RANGE;
    Camera near(view(Kind::PERSPECTIVE, {}, 1.05 * CAMERA_DISTANCE_RANGE.first, 10.0, 20.0),
            WINDOW);
    CHECK(!near.dolly(1.0, {100.0, 100.0}));
    CHECK(near.view().distance_m == 1.05 * CAMERA_DISTANCE_RANGE.first);
    CHECK(near.view().target == Vec());
    CHECK(near.dolly(-1.0, {100.0, 100.0}));
    Camera far(view(Kind::ORTHOGRAPHIC, {}, CAMERA_DISTANCE_RANGE.second / 1.05, 10.0, 20.0),
            WINDOW);
    CHECK(!far.dolly(-1.0, {100.0, 100.0}) && far.dolly(1.0, {100.0, 100.0}));
}

// Turning: the eye moves against the drag around the target, which stays at the window's centre,
// and the pitch stops at the poles, where turning sideways still turns the view about its axis
void test_orbit() {
    for (const Kind kind : KINDS) {
        const Vec target(-3e8, 1e8, 7e7);
        Camera camera(view(kind, target, 2e9, 30.0, 10.0), WINDOW);
        const Projection before = camera.projection();
        camera.orbit({20.0, 0.0});
        const Projection right = camera.projection();
        CHECK_NEAR(camera.view().yaw_rad,
                30.0 * DEG - 20.0 * Constants::Graphics::CAMERA_TURN_RAD_PER_PX, 1e-15);
        // What is in front moves right
        CHECK((right.eye_position() - before.eye_position()).dot(before.right) < 0.0);
        CHECK_VEC(right.to_window(target), Vec(800.0, 450.0, 2e9), 1e-6);
        camera.orbit({0.0, 10.0});
        CHECK(camera.projection().eye.z > right.eye.z);  // dragged down: from higher up
        CHECK_NEAR(camera.view().pitch_rad,
                10.0 * DEG + 10.0 * Constants::Graphics::CAMERA_TURN_RAD_PER_PX, 1e-15);

        // Past the pole the pitch stays at 90 degrees, looking straight down
        camera.orbit({0.0, 1e4});
        CHECK(camera.view().pitch_rad == PI / 2.0);
        const Projection pole = camera.projection();
        CHECK_VEC(pole.forward, Vec(0.0, 0.0, -1.0), 1e-15);
        CHECK_VEC(pole.to_window(target), Vec(800.0, 450.0, 2e9), 1e-6);
        // Sideways at the pole, the view turns about its axis: right turns with the yaw
        const double yaw = camera.view().yaw_rad;
        camera.orbit({100.0, 0.0});
        const Projection turned = camera.projection();
        const double turn = 100.0 * Constants::Graphics::CAMERA_TURN_RAD_PER_PX;
        CHECK_NEAR(camera.view().yaw_rad, yaw - turn, 1e-15);
        CHECK_NEAR(turned.right.dot(pole.right), std::cos(turn), 1e-15);
        CHECK_VEC(turned.forward, Vec(0.0, 0.0, -1.0), 1e-15);
        CHECK_NEAR(turned.down.length(), 1.0, 1e-15);
        // And down to the other pole
        camera.orbit({0.0, -1e5});
        CHECK(camera.view().pitch_rad == -PI / 2.0);
        CHECK_VEC(camera.projection().forward, Vec(0.0, 0.0, 1.0), 1e-15);
        CHECK_VEC(camera.projection().right.cross(camera.projection().down),
                camera.projection().forward, 1e-15);
    }
    // The yaw stays within half a turn of 0
    Camera spun(view(Kind::PERSPECTIVE, {}, 1.0, 170.0, 0.0), WINDOW);
    spun.orbit({-20.0 / Constants::Graphics::CAMERA_TURN_RAD_PER_PX * DEG, 0.0});  // +20 deg
    CHECK_NEAR(spun.view().yaw_rad, -170.0 * DEG, 1e-12);
}

// Perspective shows only what is in front of the near plane, a fraction of the distance ahead of
// the eye; orthographic shows every depth
void test_near_plane() {
    const Vec target(1e11, 0.0, 0.0);
    const double distance = 1e10;
    const Camera camera(view(Kind::PERSPECTIVE, target, distance, 0.0, 0.0), WINDOW);  // from +x
    const Projection projection = camera.projection();
    const double near_m = Constants::Graphics::CAMERA_NEAR_FRACTION * distance;
    const Vec eye = target + Vec(distance, 0.0, 0.0);
    CHECK(projection.in_front(target) && projection.in_front(eye - Vec(1.01 * near_m, 0.0, 0.0)));
    CHECK(!projection.in_front(eye - Vec(0.99 * near_m, 0.0, 0.0)));
    CHECK(!projection.in_front(eye) && !projection.in_front(eye + Vec(1e9, 3e9, 0.0)));
    CHECK(!projection.in_front(target + Vec(2.0 * distance, 0.0, 0.0)));  // behind the camera
    Camera ortho = camera;
    ortho.set_projection(Kind::ORTHOGRAPHIC);
    CHECK(ortho.projection().in_front(eye) && ortho.projection().in_front(eye + Vec(1e12, 0, 0)));
}

// Switching projections keeps the target's scale: what is at its depth stays in place
void test_switch_projection() {
    for (Camera camera : assorted_cameras()) {
        const Kind kind = camera.view().kind;
        const Projection a = camera.projection();
        const Vec point = under(camera, {300.0, 700.0});
        const Vec nearer = point - 0.5 * camera.view().distance_m * a.forward;
        camera.set_projection(kind == Kind::PERSPECTIVE ? Kind::ORTHOGRAPHIC : Kind::PERSPECTIVE);
        const Projection b = camera.projection();
        CHECK(b.kind != kind);
        CHECK(a.reference_scale == b.reference_scale && a.eye == b.eye);
        CHECK_VEC(window_of(camera, point), sf::Vector2<double>(300.0, 700.0), 1e-6);
        // Closer than the target, perspective spreads points out from the centre
        const Projection& perspective = kind == Kind::PERSPECTIVE ? a : b;
        const Projection& orthographic = kind == Kind::PERSPECTIVE ? b : a;
        const Vec p = perspective.to_window(nearer), o = orthographic.to_window(nearer);
        CHECK_NEAR(p.x - 800.0, 2.0 * (o.x - 800.0), 1e-6);
        CHECK_NEAR(p.y - 450.0, 2.0 * (o.y - 450.0), 1e-6);
    }
}

// Reset returns to the starting view; the top view looks down the z axis, keeping the yaw;
// following moves the target, and the eye with it; a resize keeps the target at the centre and
// the field of view across the height
void test_reset_top_view_and_resize() {
    const Camera::View start = view(Kind::PERSPECTIVE, {4e9, -2e9, 1e9}, 8e9, 120.0, -30.0, 60.0);
    Camera camera(start, WINDOW);
    camera.orbit({120.0, -40.0});
    camera.pan({30.0, 10.0});
    CHECK(camera.dolly(4.0, {100.0, 800.0}));
    camera.set_projection(Kind::ORTHOGRAPHIC);
    camera.move_target({1e9, 2e9, 3e9});

    camera.roll(0.4);
    camera.top_view();
    const Camera::View& top = camera.view();
    CHECK(top.pitch_rad == PI / 2.0 && top.kind == Kind::ORTHOGRAPHIC && top.roll_rad == 0.0);
    CHECK_NEAR(top.yaw_rad, 120.0 * DEG - 120.0 * Constants::Graphics::CAMERA_TURN_RAD_PER_PX,
            1e-15);
    CHECK_VEC(camera.projection().forward, Vec(0.0, 0.0, -1.0), 1e-15);

    camera.roll(-1.2);
    camera.reset();
    const Camera::View& reset = camera.view();
    CHECK(reset.kind == start.kind && reset.target == start.target);
    CHECK(reset.distance_m == start.distance_m && reset.yaw_rad == start.yaw_rad);
    CHECK(reset.pitch_rad == start.pitch_rad && reset.fov_rad == start.fov_rad);
    CHECK(reset.roll_rad == 0.0);

    const Vec eye = camera.projection().eye_position();
    camera.move_target({5e8, -5e8, 2e8});
    CHECK_VEC(camera.projection().eye_position(), eye + Vec(5e8, -5e8, 2e8), 1e-6);
    camera.centre_on({1.0, 2.0, 3.0});
    CHECK(camera.view().target == Vec(1.0, 2.0, 3.0));
    CHECK_VEC(window_of(camera, {1.0, 2.0, 3.0}), WINDOW / 2.0, 1e-9);

    const double scale = camera.target_scale();
    camera.resize({800.0, 1800.0});
    CHECK(camera.window_size() == sf::Vector2<double>(800.0, 1800.0));
    CHECK_VEC(window_of(camera, {1.0, 2.0, 3.0}), sf::Vector2<double>(400.0, 900.0), 1e-9);
    CHECK_NEAR(camera.target_scale(), 2.0 * scale, 1e-12 * scale);
}

// Following a body far from the origin, the target moves by each frame's change of the body's
// position, and those moves add up exactly: through 100,000 frames the target keeps an offset
// from the body that its coordinates can't hold, a tenth of their ulp, to the last bit. The camera,
// 100 um from it, then shows the body and the next point of the world's grid beside it, 30 um
// away, where a camera at the origin shows them, and pans and dollies there as that one does: an
// eye placed in world coordinates would round to that ulp.
void test_following() {
    for (const Kind kind : KINDS) {
        Vec body(1.4e11, -5.3e10, 2.1e7);
        Camera camera(view(kind, body, 1e-4, 30.0, 40.0), WINDOW);
        const Vec offset(3e-6, -2e-6, 1e-6);
        camera.move_target(offset);
        // 100 s of an orbit at 30 km/s, in frames of 1 to 1.5 ms
        const Vec velocity(-1.1e4, 2.8e4, 15.0);
        for (int frame = 0; frame < 100000; frame++) {
            const Vec moved = body + (1e-3 + 5e-4 * std::sin(frame)) * velocity;
            camera.move_target(moved - body);
            body = moved;
        }
        CHECK_VEC(camera.target_offset(body), offset, 1e-20);

        Camera at_origin(view(kind, offset, 1e-4, 30.0, 40.0), WINDOW);
        const Vec beside(std::nextafter(body.x, 2.0 * body.x) - body.x, 0.0, 0.0);
        CHECK(beside.x > 2e-5 && beside.x < 4e-5);
        CHECK_VEC(window_of(camera, body), window_of(at_origin, {}), 1e-6);
        CHECK_VEC(window_of(camera, body + beside), window_of(at_origin, beside), 1e-6);
        CHECK((window_of(camera, body) - WINDOW / 2.0).length() > 10.0);
        camera.pan({50.0, -20.0});
        at_origin.pan({50.0, -20.0});
        CHECK_VEC(window_of(camera, body), window_of(at_origin, {}), 1e-6);
        CHECK(camera.dolly(10.0, {300.0, 600.0}) && at_origin.dolly(10.0, {300.0, 600.0}));
        CHECK_VEC(window_of(camera, body + beside), window_of(at_origin, beside), 1e-6);
        // Centred on it, at the window's centre
        camera.centre_on(body);
        CHECK(camera.target_offset(body) == Vec());
        CHECK_VEC(window_of(camera, body), WINDOW / 2.0, 1e-9);
    }
}

// The eye is placed in world coordinates while their rounding moves what is at the target's depth
// by at most CAMERA_ROUNDING_MAX_PX, and from the target closer in: 17 m from a body at 1.4e11 m,
// whose coordinates are 30 um apart. Either way the camera shows the same.
void test_projection_origin() {
    using Constants::Graphics::CAMERA_ROUNDING_MAX_PX;
    const Vec target(1.4e11, -5.3e10, 2.1e7);
    const double ulp = std::nextafter(1.4e11, 2e11) - 1.4e11;
    const double focal_px = 450.0 / std::tan(22.5 * DEG);
    const double threshold = 0.5 * ulp * focal_px / CAMERA_ROUNDING_MAX_PX;
    for (const Kind kind : KINDS) {
        for (const double factor : {0.5, 2.0}) {
            const Camera camera(view(kind, target, factor * threshold, 30.0, 40.0), WINDOW);
            const Projection p = camera.projection();
            CHECK((p.origin == Vec()) == (factor > 1.0));
            CHECK((p.origin == target) == (factor < 1.0));
            CHECK_VEC(p.eye_position(), target - factor * threshold * p.forward, ulp);
            // The other way round
            Projection other = p;
            other.origin = p.origin == Vec() ? target : Vec();
            other.eye = p.eye_position() - other.origin;
            for (const Vec offset : {Vec(), Vec(2.0, -3.0, 1.0), Vec(-4.0, 0.0, -2.5)}) {
                const Vec a = p.to_window(target + offset), b = other.to_window(target + offset);
                CHECK_NEAR(a.x, b.x, 2.0 * CAMERA_ROUNDING_MAX_PX);
                CHECK_NEAR(a.y, b.y, 2.0 * CAMERA_ROUNDING_MAX_PX);
            }
        }
    }
}

// Looking around turns the view as turning around the target does, the same yaw and pitch, but
// around the eye, which stays put; the target moves with the view, at the same distance
void test_look() {
    using Constants::Graphics::CAMERA_TURN_RAD_PER_PX;
    for (Camera camera : assorted_cameras()) {
        Camera turned = camera;
        const Projection before = camera.projection();
        const Vec target = camera.view().target;  // the projection's origin
        const double distance = camera.view().distance_m;
        const sf::Vector2<double> drag(37.0, -21.0);
        camera.look(drag);
        turned.orbit(drag);
        const Projection after = camera.projection();
        CHECK(camera.view().yaw_rad == turned.view().yaw_rad);
        CHECK(camera.view().pitch_rad == turned.view().pitch_rad);
        CHECK_VEC(after.forward, turned.projection().forward, 1e-15);
        // The eye from the old target, as it was (to the rounding of its world coordinates)
        CHECK_VEC(camera.target_offset(target) - distance * after.forward,
                before.eye_position() - target, 1e-4);
        CHECK(camera.view().distance_m == distance);
        // Away from the poles, the view turns right and up: what was ahead moves left and down
        if (std::abs(before.forward.z) < 0.99) {
            CHECK(after.forward.dot(before.right) > 0.0 && after.forward.dot(before.down) < 0.0);
            CHECK_NEAR(std::acos(after.forward.dot(before.forward)),
                    CAMERA_TURN_RAD_PER_PX * drag.length(), 0.2 * CAMERA_TURN_RAD_PER_PX * 40.0);
        }
    }
    // At the pole the pitch stops, and the eye still stays put
    const Vec target(1e11, 0.0, 0.0);
    Camera camera(view(Kind::PERSPECTIVE, target, 1e9, 10.0, 85.0), WINDOW);
    const Vec eye = camera.projection().eye_position();
    camera.look({0.0, 1e4});
    CHECK(camera.view().pitch_rad == PI / 2.0);
    CHECK_VEC(camera.target_offset(target) - 1e9 * camera.projection().forward, eye - target,
            1e-4);
}

// Translating moves the eye and the target together along the camera's axes, which stay: what is
// at the target's depth moves the other way on screen, in perspective nearer by the forward step
void test_translate() {
    for (Camera camera : assorted_cameras()) {
        const Projection before = camera.projection();
        const Camera::View view_before = camera.view();
        const Vec point = under(camera, {500.0, 300.0});
        const Vec step(2e7, -1e7, 5e8);
        camera.translate(step);
        const Projection after = camera.projection();
        const Vec moved = step.x * before.right + step.y * before.down + step.z * before.forward;
        CHECK_VEC(camera.target_offset(view_before.target), moved, 1e-6);
        CHECK_VEC(after.eye_position() - before.eye_position(), moved, 1e-4);
        CHECK(after.forward == before.forward && after.right == before.right);
        CHECK(camera.view().distance_m == view_before.distance_m);
        CHECK(camera.view().yaw_rad == view_before.yaw_rad);
        CHECK(camera.view().pitch_rad == view_before.pitch_rad);
        // Sideways: the point moves against the step; forward, it stays in orthographic and
        // spreads out from the centre in perspective, 6/5 times as far at 5/6 of the distance
        const sf::Vector2<double> offset(500.0 - 800.0, 300.0 - 450.0);
        const double k = before.kind == Kind::PERSPECTIVE ? 3e9 / (3e9 - 5e8) : 1.0;
        const sf::Vector2<double> expected = WINDOW / 2.0
                                             + k * (offset - before.reference_scale
                                                                     * sf::Vector2<double>(
                                                                             step.x, step.y));
        CHECK_VEC(window_of(camera, point), expected, 1e-6);
    }
}

// Scaling the distance about the eye: the eye stays, the target moves along the view's axis, and
// perspective shows every point where it did, at its depth, while orthographic's scale follows
// the distance; out of the distance's range the camera stays as it is, and the range's ends are
// reached from any distance
void test_scale_distance() {
    using Constants::Graphics::CAMERA_DISTANCE_RANGE;
    for (const Camera& start : assorted_cameras()) {
        const Projection before = start.projection();
        const Vec target = start.view().target;
        const double distance = start.view().distance_m;
        const Vec points[] = {target, target + Vec(2e8, -5e8, 7e8), target + 4e9 * before.forward};
        for (const double factor : {1.25, 0.8, 1e-6, 1e9}) {
            Camera camera = start;
            CHECK(camera.scale_distance(factor));
            const Projection after = camera.projection();
            CHECK(camera.view().distance_m == factor * distance);
            CHECK(camera.view().yaw_rad == start.view().yaw_rad);
            CHECK(camera.view().pitch_rad == start.view().pitch_rad);
            CHECK(after.forward == before.forward);
            // The eye from the old target, as it was (to the rounding of its world coordinates)
            CHECK_VEC(camera.target_offset(target) - factor * distance * after.forward,
                    -distance * before.forward, 1e-4 * std::max(factor, 1.0));
            CHECK_VEC(camera.target_offset(target), (factor - 1.0) * distance * before.forward,
                    1e-4 * std::max(factor, 1.0));
            CHECK_NEAR(after.near_m, factor * before.near_m, 1e-12 * factor * before.near_m);
            if (start.view().kind == Kind::PERSPECTIVE) {
                for (const Vec point : points) {
                    // Relative to the old target: the eye may be placed from the new one
                    const Vec was = before.to_camera(point), is = after.to_camera(point);
                    CHECK_VEC(is, was, 1e-4 * std::max(factor, 1.0));
                }
                CHECK(after.scale == before.scale);
            }
            else {
                CHECK_NEAR(after.scale, before.scale / factor, 1e-12 * before.scale / factor);
            }
        }
        // Out of range: refused, and nothing moves
        Camera camera = start;
        CHECK(!camera.scale_distance(2.0 * CAMERA_DISTANCE_RANGE.second / distance));
        CHECK(!camera.scale_distance(0.5 * CAMERA_DISTANCE_RANGE.first / distance));
        CHECK(!camera.scale_distance(std::nan("")));
        CHECK(camera.view().distance_m == distance && camera.view().target == target);
        CHECK(camera.target_offset(target) == Vec());
    }
    // Through the whole range and back, the target 1e54 m away on the way, the eye is where it
    // was to the rounding of its own coordinates (a body 1e11 m out: 15 um), and so is a body's
    // place in the window; looking around from there doesn't move it either
    const Vec sun(1.2e11, -4e10, 3e9);
    for (const double start_m : {3e9, 1e-3}) {
        Camera camera(view(Kind::PERSPECTIVE, sun, start_m, 35.0, 20.0), WINDOW);
        const Vec eye = camera.projection().eye_position();
        const sf::Vector2<double> seen = window_of(camera, sun + Vec(1e8, 2e8, -1e8));
        int steps = 0;
        while (camera.scale_distance(1.25)) {
            steps++;
        }
        CHECK(camera.view().distance_m > 1e53);
        CHECK_VEC(camera.projection().eye_position(), eye, 1e-4);
        // After each look, not only there and back, where a rounded move cancels itself
        camera.look({300.0, -120.0});
        CHECK_VEC(camera.projection().eye_position(), eye, 1e-4);
        camera.look({-300.0, 120.0});
        CHECK_VEC(camera.projection().eye_position(), eye, 1e-4);
        while (camera.scale_distance(0.8)) {
        }
        CHECK(camera.view().distance_m < 1e-8);
        CHECK_VEC(camera.projection().eye_position(), eye, 1e-4);
        while (camera.view().distance_m < 0.99 * start_m && camera.scale_distance(1.25)) {
        }
        CHECK_VEC(camera.projection().eye_position(), eye, 1e-4);
        if (start_m > 1.0) {
            CHECK_NEAR((window_of(camera, sun + Vec(1e8, 2e8, -1e8)) - seen).length(), 0.0, 1.0);
        }
        CHECK(steps > 400);
    }
    // The same limits from anywhere: steps of a factor stop within one of the range's ends
    for (const double distance : {1e-3, 1e13, 1e24}) {
        Camera camera(view(Kind::PERSPECTIVE, {}, distance, 0.0, 0.0), WINDOW);
        while (camera.scale_distance(1.25)) {
        }
        CHECK(camera.view().distance_m > CAMERA_DISTANCE_RANGE.second / 1.25
                && camera.view().distance_m <= CAMERA_DISTANCE_RANGE.second);
        while (camera.scale_distance(1.0 / 1.25)) {
        }
        CHECK(camera.view().distance_m < CAMERA_DISTANCE_RANGE.first * 1.25
                && camera.view().distance_m >= CAMERA_DISTANCE_RANGE.first);
    }
}

// Framing: a sphere at the target spans FRAME_FILL of the window's smaller side, its outline in
// perspective, in both projections and window shapes; within the distance's range
void test_framing() {
    using namespace Constants::Graphics;
    for (const Kind kind : KINDS) {
        for (const sf::Vector2<double> window : {WINDOW, sf::Vector2<double>(600.0, 1000.0)}) {
            Camera camera(view(kind, {1e11, 2e10, 0.0}, 1e10, 20.0, 30.0), window);
            const double radius = 7e8;
            camera.set_distance(camera.framing_distance(radius));
            const Projection projection = camera.projection();
            const double d = camera.view().distance_m;
            // The outline's radius on screen: the tangent from the eye in perspective
            const double outline = kind == Kind::PERSPECTIVE
                                           ? projection.scale * radius
                                                     / std::sqrt(d * d - radius * radius)
                                           : projection.scale * radius;
            CHECK_NEAR(outline, FRAME_FILL * std::min(window.x, window.y) / 2.0, 1e-9);
        }
    }
    Camera camera(view(Kind::PERSPECTIVE, {}, 1.0, 0.0, 0.0), WINDOW);
    CHECK(camera.framing_distance(1e60) == CAMERA_DISTANCE_RANGE.second);
    CHECK(camera.framing_distance(0.0) == CAMERA_DISTANCE_RANGE.first);
    camera.set_distance(1e-20);
    CHECK(camera.view().distance_m == CAMERA_DISTANCE_RANGE.first);
    camera.set_distance(5.0);
    CHECK(camera.view().distance_m == 5.0);
}

// Free flight: eased in, forward at FLIGHT_SPEED distances a second, FLIGHT_FAST_FACTOR times
// that with the fast key, sideways and down along the window, easing out to a stop once released;
// the same at 50 and 500 frames a second; stopped at once; at the speed of the camera's distance,
// whatever it is scaled to; and the velocity turns with the view
void test_flight() {
    using namespace Constants::Graphics;
    using Key = Flight::Key;
    const double tau = std::chrono::duration<double>(FLIGHT_EASE_TIME).count();
    const auto fly = [](Camera& camera, Flight& flight, double seconds, double fps) {
        const auto frames = static_cast<int>(std::lround(seconds * fps));
        for (int frame = 0; frame < frames; frame++) {
            flight.advance(camera, 1.0 / fps);
        }
    };
    for (const Kind kind : KINDS) {
        const double distance = 2e9;
        const Camera start(view(kind, {1.5e11, 0.0, 0.0}, distance, -60.0, 20.0), WINDOW);
        const Projection axes = start.projection();
        // Eased in: from rest it moves by w (t - tau (1 - e^(-t / tau))) at the speed w, then
        // after a few time constants at full speed
        Camera camera = start;
        Flight flight;
        CHECK(!flight.advance(camera, 0.01));
        flight.set_key(Key::FORWARD, true);
        fly(camera, flight, 0.05, 100.0);
        CHECK_VEC(camera.target_offset(start.view().target),
                FLIGHT_SPEED * distance * (0.05 - tau * (1.0 - std::exp(-0.05 / tau)))
                        * axes.forward,
                1e-9 * distance);
        fly(camera, flight, 1.95, 100.0);
        Vec at = camera.view().target;
        fly(camera, flight, 1.0, 100.0);
        CHECK_VEC(camera.target_offset(at), FLIGHT_SPEED * distance * axes.forward,
                1e-6 * distance);
        // Twice as fast with the fast key, and down and left at full speed too
        flight.set_key(Key::FAST, true);
        flight.set_key(Key::FORWARD, false);
        flight.set_key(Key::DOWN, true);
        flight.set_key(Key::LEFT, true);
        fly(camera, flight, 2.0, 100.0);
        at = camera.view().target;
        fly(camera, flight, 1.0, 100.0);
        CHECK_VEC(camera.target_offset(at),
                FLIGHT_FAST_FACTOR * FLIGHT_SPEED * distance * (axes.down - axes.right),
                1e-6 * distance);
        // Released, it eases out: by the speed times the time constant, then stops
        flight.release_keys();
        at = camera.view().target;
        fly(camera, flight, 20.0 * tau, 100.0);
        CHECK_VEC(camera.target_offset(at),
                FLIGHT_FAST_FACTOR * FLIGHT_SPEED * distance * tau * (axes.down - axes.right),
                1e-3 * distance);
        CHECK(!flight.advance(camera, 0.01));
        CHECK(camera.view().distance_m == distance);

        // Frame rates: half a second forward and up, then released for half a second (before
        // the stop, which comes at a frame)
        std::vector<Vec> ends;
        for (const double fps : {50.0, 500.0}) {
            Camera flown = start;
            Flight keys;
            keys.set_key(Key::FORWARD, true);
            keys.set_key(Key::UP, true);
            fly(flown, keys, 0.5, fps);
            keys.release_keys();
            fly(flown, keys, 0.5, fps);
            ends.push_back(flown.target_offset(start.view().target));
        }
        CHECK_VEC(ends[0], ends[1], 1e-9 * distance);
        CHECK(ends[0].dot(axes.forward) > 0.0 && ends[0].dot(axes.down) < 0.0);

        // Stopped at once while coasting, and with a key held, eased in again from rest
        Flight stopping;
        stopping.set_key(Key::FAST, true);
        stopping.set_key(Key::BACK, true);
        Camera stopped = start;
        fly(stopped, stopping, 0.5, 100.0);
        stopping.set_key(Key::BACK, false);
        fly(stopped, stopping, 0.1, 100.0);
        stopping.stop();
        CHECK(!stopping.advance(stopped, 0.01));
        stopping.set_key(Key::BACK, true);
        at = stopped.view().target;
        stopping.stop();
        fly(stopped, stopping, 0.05, 100.0);
        CHECK_VEC(stopped.target_offset(at),
                -FLIGHT_FAST_FACTOR * FLIGHT_SPEED * distance
                        * (0.05 - tau * (1.0 - std::exp(-0.05 / tau))) * axes.forward,
                1e-9 * distance);

        // Its speed is the camera's distance's: a distance scaled about the eye scales it, and
        // at a tiny one it still eases out, by its speed there times the time constant
        Flight paced;
        CHECK(paced.speed() == FLIGHT_SPEED);
        paced.set_key(Key::FAST, true);
        CHECK(paced.speed() == FLIGHT_FAST_FACTOR * FLIGHT_SPEED);
        paced.set_key(Key::FAST, false);
        paced.set_key(Key::FORWARD, true);
        Camera paced_camera = start;
        const double faster = std::pow(FLIGHT_SPEED_STEP, 3);
        CHECK(paced_camera.scale_distance(faster));
        fly(paced_camera, paced, 2.0, 100.0);
        at = paced_camera.view().target;
        fly(paced_camera, paced, 1.0, 100.0);
        CHECK_VEC(paced_camera.target_offset(at), FLIGHT_SPEED * faster * distance * axes.forward,
                1e-6 * distance);
        CHECK(paced_camera.view().distance_m == faster * distance);
        const double slow = 1e-12 * distance;
        Camera slow_camera = start;
        CHECK(slow_camera.scale_distance(1e-12));
        paced.stop();
        fly(slow_camera, paced, 2.0, 100.0);
        paced.release_keys();
        const Vec slow_from = slow_camera.view().target;  // rounded: its ulp is 30 um
        const Vec slow_rounding = slow_camera.target_offset(slow_from);
        fly(slow_camera, paced, 20.0 * tau, 100.0);
        CHECK_VEC(slow_camera.target_offset(slow_from) - slow_rounding,
                FLIGHT_SPEED * slow * tau * axes.forward, 1e-3 * FLIGHT_SPEED * slow * tau);
        CHECK(!paced.advance(slow_camera, 0.01));

        // Looking around while flying forward: it goes where the camera looks
        Camera steered = start;
        Flight ahead;
        ahead.set_key(Key::FORWARD, true);
        fly(steered, ahead, 1.0, 100.0);
        steered.look({200.0, 0.0});
        at = steered.view().target;
        fly(steered, ahead, 0.1, 100.0);
        const Vec step = steered.target_offset(at);
        CHECK_NEAR(step.dot(steered.projection().forward) / step.length(), 1.0, 1e-12);
    }
}

// A rolled camera: its window axes turn about the view's axis, counter-clockwise as seen from
// behind it, so that the picture turns clockwise, while the eye, the target and what is at the
// window's centre stay; an unrolled one is as before, to the bit; the roll wraps; a drag turns
// the view the way it goes on screen; panning and dollying keep what is under the cursor
void test_roll() {
    using Constants::Graphics::CAMERA_TURN_RAD_PER_PX;
    for (const Kind kind : KINDS) {
        const Vec target(1.5e11, -4e10, 2e9);
        const Camera level(view(kind, target, 3e9, 30.0, 40.0), WINDOW);
        const Projection flat = level.projection();
        Camera camera = level;
        camera.roll(0.0);
        CHECK(camera.projection() == flat);
        camera.roll(0.5);
        CHECK(camera.view().roll_rad == 0.5);
        const Projection rolled = camera.projection();
        CHECK(rolled.forward == flat.forward && rolled.eye == flat.eye);
        CHECK(rolled.origin == flat.origin && rolled.scale == flat.scale);
        CHECK(camera.view().target == target);
        CHECK_VEC(rolled.right, std::cos(0.5) * flat.right - std::sin(0.5) * flat.down, 1e-15);
        CHECK_VEC(rolled.down, std::cos(0.5) * flat.down + std::sin(0.5) * flat.right, 1e-15);
        CHECK_VEC(rolled.right.cross(rolled.down), rolled.forward, 1e-15);
        // What was right of the target is now below right: the picture turned clockwise by as much
        CHECK_VEC(window_of(camera, target), WINDOW / 2.0, 1e-6);
        const sf::Vector2<double> beside =
                window_of(camera, target + 1e8 * flat.right) - WINDOW / 2.0;
        CHECK_NEAR(std::atan2(beside.y, beside.x), 0.5, 1e-12);
        CHECK_NEAR(beside.length(), 1e8 * camera.target_scale(), 1e-9);
        // A turn more is the same roll
        Camera wrapped = camera;
        wrapped.roll(2.0 * PI);
        CHECK_NEAR(wrapped.view().roll_rad, 0.5, 1e-15);
        wrapped.roll(3.0);
        CHECK_NEAR(wrapped.view().roll_rad, 3.5 - 2.0 * PI, 1e-15);

        // Dragged along the window's axes, what is in front of the target follows the cursor,
        // whatever the roll: a point between the eye and the target moves the way of the drag
        for (const double roll : {0.0, 0.5, PI / 2.0, -2.0}) {
            for (const sf::Vector2<double> drag : {sf::Vector2<double>(8.0, 0.0),
                         sf::Vector2<double>(0.0, 8.0), sf::Vector2<double>(-5.0, 6.0)}) {
                Camera turning = level;
                turning.roll(roll);
                const Vec ahead = target - 1e9 * turning.projection().forward;
                const sf::Vector2<double> before = window_of(turning, ahead);
                turning.orbit(drag);
                const sf::Vector2<double> moved = window_of(turning, ahead) - before;
                CHECK(moved.dot(drag) / (moved.length() * drag.length()) > 0.99);
                CHECK_NEAR(turning.view().roll_rad, std::remainder(roll, 2.0 * PI), 1e-15);
                // As an unrolled camera turns for the drag along its own axes, which shows the
                // point move as far, along them
                Camera unrolled = level;
                const sf::Vector2<double> level_before = window_of(unrolled, ahead);
                unrolled.orbit({std::cos(roll) * drag.x + std::sin(roll) * drag.y,
                        std::cos(roll) * drag.y - std::sin(roll) * drag.x});
                CHECK_NEAR(turning.view().yaw_rad, unrolled.view().yaw_rad, 1e-15);
                CHECK_NEAR(turning.view().pitch_rad, unrolled.view().pitch_rad, 1e-15);
                const sf::Vector2<double> along = window_of(unrolled, ahead) - level_before;
                CHECK_VEC(moved,
                        sf::Vector2<double>(std::cos(roll) * along.x - std::sin(roll) * along.y,
                                std::cos(roll) * along.y + std::sin(roll) * along.x),
                        1e-9);
                // Looking around likewise, about the eye
                Camera looking = level;
                looking.roll(roll);
                const Vec eye = looking.eye_offset(target);
                looking.look(drag);
                CHECK(looking.view().yaw_rad == turning.view().yaw_rad);
                CHECK_VEC(looking.eye_offset(target), eye, 1e-6);
            }
        }

        // Panning and dollying keep the point under the cursor at the target's depth
        const sf::Vector2<double> cursor(1100.0, 300.0);
        Camera panned = camera;
        const Vec grabbed = under(panned, cursor);
        panned.pan({40.0, -25.0});
        CHECK_VEC(window_of(panned, grabbed), cursor + sf::Vector2<double>(40.0, -25.0), 1e-6);
        Camera dollied = camera;
        const Vec pointed = under(dollied, cursor);
        CHECK(dollied.dolly(5.0, cursor));
        CHECK_VEC(window_of(dollied, pointed), cursor, 1e-6);
        CHECK(dollied.view().roll_rad == 0.5);
    }
}

// Aiming turns the camera about its eye, which stays exactly where it is, to look along a
// direction at a distance: the yaw and the pitch are the direction's, the roll stays, straight up
// and down keep the yaw, and the distance stays in its range
void test_aim() {
    using Constants::Graphics::CAMERA_DISTANCE_RANGE;
    for (Camera camera : assorted_cameras()) {
        camera.roll(0.7);
        const Vec target = camera.view().target;
        const double distance = camera.view().distance_m;
        // The eye's offset from a point: the target's and the way to the eye
        const Vec eye = camera.eye_offset(target);
        CHECK_VEC(eye, -distance * camera.projection().forward, 1e-9 * distance);
        CHECK_VEC(camera.eye_offset({1e11, 2e10, -3e9}),
                camera.target_offset({1e11, 2e10, -3e9}) + eye, 1e-9 * distance);
        for (const Vec direction : {Vec(1.0, 0.0, 0.0), Vec(-0.3, 0.8, 0.52), Vec(0.2, -0.1, -0.97),
                     Vec(-1.0, -2.0, 0.5)}) {
            const Vec forward = direction / direction.length();
            Camera aimed = camera;
            aimed.aim(forward, 2.5 * distance);
            CHECK_VEC(aimed.projection().forward, forward, 1e-15);
            CHECK(aimed.view().distance_m == 2.5 * distance);
            CHECK(aimed.view().roll_rad == camera.view().roll_rad);
            // The eye, to a part in 1e15 of the distances involved
            CHECK_VEC(aimed.eye_offset(target), eye, 1e-14 * distance);
            // The target is the distance ahead of the eye
            CHECK_VEC(aimed.target_offset(target), eye + 2.5 * distance * forward,
                    1e-14 * distance);
        }
        // Straight up and down: the yaw stays, as looking down the pole keeps it
        for (const double up : {1.0, -1.0}) {
            Camera vertical = camera;
            vertical.aim({0.0, 0.0, up}, distance);
            CHECK(vertical.view().yaw_rad == camera.view().yaw_rad);
            CHECK(vertical.view().pitch_rad == -up * PI / 2.0);
            CHECK_VEC(vertical.projection().forward, Vec(0.0, 0.0, up), 1e-15);
            CHECK_VEC(vertical.eye_offset(target), eye, 1e-14 * distance);
        }
        Camera far = camera;
        far.aim({0.0, 1.0, 0.0}, 1e60);
        CHECK(far.view().distance_m == CAMERA_DISTANCE_RANGE.second);
        far.aim({0.0, 1.0, 0.0}, 0.0);
        CHECK(far.view().distance_m == CAMERA_DISTANCE_RANGE.first);
    }
    // Many aims back and forth leave the eye where it was: a body tracked for an hour of frames
    const Vec target(1.4e11, -2e10, 3e9);
    Camera tracking(view(Kind::PERSPECTIVE, target, 4e8, 20.0, 5.0), WINDOW);
    const Vec eye = tracking.eye_offset(target);
    for (int frame = 0; frame < 400'000; frame++) {
        const double angle = 1e-5 * frame;
        tracking.aim({std::cos(angle), std::sin(angle), 0.3 * std::sin(7.0 * angle)},
                4e8 * (1.0 + 0.5 * std::sin(3.0 * angle)));
    }
    CHECK_VEC(tracking.eye_offset(target), eye, 1e-6);
}

// The flight's roll: the roll keys turn the camera about its view's axis, counter-clockwise for
// the left one, eased in and out like its velocity, at FLIGHT_ROLL_RATE whatever the fast key;
// the eye and the target stay; both keys cancel; the same at 50 and 500 frames a second
void test_flight_roll() {
    using namespace Constants::Graphics;
    using Key = Flight::Key;
    const double tau = std::chrono::duration<double>(FLIGHT_EASE_TIME).count();
    const auto fly = [](Camera& camera, Flight& flight, double seconds, double fps) {
        const auto frames = static_cast<int>(std::lround(seconds * fps));
        for (int frame = 0; frame < frames; frame++) {
            flight.advance(camera, 1.0 / fps);
        }
    };
    const auto rolled = [](const Camera& camera, double from) {
        return std::remainder(camera.view().roll_rad - from, 2.0 * PI);
    };
    const Camera start(view(Kind::PERSPECTIVE, {1.5e11, 0.0, 0.0}, 2e9, -60.0, 20.0), WINDOW);
    Camera camera = start;
    Flight flight;
    flight.set_key(Key::ROLL_LEFT, true);
    CHECK(flight.is_held(Key::ROLL_LEFT) && !flight.is_held(Key::ROLL_RIGHT));
    CHECK(flight.advance(camera, 0.01));
    fly(camera, flight, 0.04, 100.0);
    CHECK_NEAR(camera.view().roll_rad,
            FLIGHT_ROLL_RATE * (0.05 - tau * (1.0 - std::exp(-0.05 / tau))), 1e-12);
    fly(camera, flight, 1.95, 100.0);
    double from = camera.view().roll_rad;
    fly(camera, flight, 0.5, 100.0);
    CHECK_NEAR(rolled(camera, from), 0.5 * FLIGHT_ROLL_RATE, 1e-6);
    // The fast key doesn't speed it up, and the camera doesn't move
    flight.set_key(Key::FAST, true);
    from = camera.view().roll_rad;
    fly(camera, flight, 0.5, 100.0);
    CHECK_NEAR(rolled(camera, from), 0.5 * FLIGHT_ROLL_RATE, 1e-6);
    CHECK(camera.view().target == start.view().target);
    CHECK(camera.view().yaw_rad == start.view().yaw_rad);
    CHECK(camera.view().pitch_rad == start.view().pitch_rad);
    // The other way
    flight.set_key(Key::ROLL_LEFT, false);
    flight.set_key(Key::ROLL_RIGHT, true);
    fly(camera, flight, 2.0, 100.0);
    from = camera.view().roll_rad;
    fly(camera, flight, 0.5, 100.0);
    CHECK_NEAR(rolled(camera, from), -0.5 * FLIGHT_ROLL_RATE, 1e-6);
    // Both at once level the camera, from the rate it rolls at: exactly level in the end, where
    // it stays
    CHECK(std::abs(camera.view().roll_rad) > 0.1);
    flight.set_key(Key::ROLL_LEFT, true);
    fly(camera, flight, 4.0, 100.0);
    CHECK(camera.view().roll_rad == 0.0);
    CHECK(!flight.advance(camera, 0.01));
    CHECK(camera.view().target == start.view().target);
    // Released, it eases out by its rate times the time constant, then stops
    flight.set_key(Key::ROLL_LEFT, false);
    fly(camera, flight, 2.0, 100.0);
    flight.release_keys();
    from = camera.view().roll_rad;
    fly(camera, flight, 20.0 * tau, 100.0);
    CHECK_NEAR(rolled(camera, from), -FLIGHT_ROLL_RATE * tau, 1e-3 * FLIGHT_ROLL_RATE * tau);
    CHECK(!flight.advance(camera, 0.01));
    // Stopped at once
    flight.set_key(Key::ROLL_RIGHT, true);
    fly(camera, flight, 0.5, 100.0);
    flight.set_key(Key::ROLL_RIGHT, false);
    flight.stop();
    CHECK(!flight.advance(camera, 0.01));
    // Frame rates: rolling while flying forward, then coasting
    std::vector<double> rolls;
    std::vector<Vec> ends;
    for (const double fps : {50.0, 500.0}) {
        Camera flown = start;
        Flight keys;
        keys.set_key(Key::ROLL_LEFT, true);
        keys.set_key(Key::FORWARD, true);
        fly(flown, keys, 0.5, fps);
        keys.release_keys();
        fly(flown, keys, 0.3, fps);
        rolls.push_back(flown.view().roll_rad);
        ends.push_back(flown.target_offset(start.view().target));
    }
    CHECK_NEAR(rolls[0], rolls[1], 1e-12);
    CHECK_VEC(ends[0], ends[1], 1e-9 * 2e9);
    CHECK(rolls[0] > 0.3);
    // Levelling from rest is a critically damped spring's way to 0, never past it, alike at 50
    // and 500 frames a second
    for (const double roll : {0.8, -2.5}) {
        std::vector<double> levelled;
        for (const double fps : {50.0, 500.0}) {
            Camera tilted = start;
            tilted.roll(roll);
            Flight keys;
            keys.set_key(Key::ROLL_LEFT, true);
            keys.set_key(Key::ROLL_RIGHT, true);
            const auto frames = static_cast<int>(std::lround(0.4 * fps));
            for (int frame = 0; frame < frames; frame++) {
                CHECK(keys.advance(tilted, 1.0 / fps));
                CHECK(tilted.view().roll_rad * roll > 0.0);
            }
            levelled.push_back(tilted.view().roll_rad);
        }
        CHECK_NEAR(levelled[0],
                roll * (1.0 + FLIGHT_LEVEL_RATE * 0.4) * std::exp(-FLIGHT_LEVEL_RATE * 0.4),
                1e-12);
        CHECK_NEAR(levelled[0], levelled[1], 1e-12);
    }
}

// Tracking a point that moves, from an eye that stays: the view turns about the eye from where
// it looked onto the point in GO_TO_TIME, eased in and out along the great circle between them,
// then looks at it exactly every frame; the target goes onto the point too, the distance by
// equal factors, or the distance stays (in flight); the roll stays; a point straight behind is
// looked at once the time is up, and one at the eye changes nothing
void test_track() {
    using namespace Constants::Graphics;
    const double duration = std::chrono::duration<double>(GO_TO_TIME).count();
    const auto angle_between = [](Vec a, Vec b) {
        return std::atan2(a.cross(b).length(), a.dot(b));
    };
    for (const Kind kind : KINDS) {
        for (const bool to_point : {true, false}) {
            const Vec target(1e11, -2e11, 3e9);
            Camera camera(view(kind, target, 4e10, 30.0, 10.0), WINDOW);
            camera.roll(0.3);
            const Vec eye = camera.eye_offset(target);
            const Vec start_forward = camera.projection().forward;
            Vec point = target + Vec(3e10, 9e10, -2e10);
            const Vec velocity(-4e10, 1e10, 3e10);  // a second
            Track track(camera);
            const auto wanted = [&] {
                const Vec to = -camera.eye_offset(point);
                return to / to.length();
            };
            // A frame in: eased from rest, a share 3 t^2 - 2 t^3 of the way round
            point += 0.01 * velocity;
            track.advance(camera, point, 0.01, to_point);
            const double t = 0.01 / duration;
            CHECK_NEAR(angle_between(start_forward, camera.projection().forward),
                    (3.0 - 2.0 * t) * t * t * angle_between(start_forward, wanted()), 1e-12);
            // Halfway through, halfway round, between where it looked and where the point is now
            for (int frame = 1; frame < 25; frame++) {
                point += 0.01 * velocity;
                track.advance(camera, point, 0.01, to_point);
            }
            const Vec halfway = camera.projection().forward;
            CHECK_NEAR(angle_between(start_forward, halfway),
                    0.5 * angle_between(start_forward, wanted()), 1e-9);
            CHECK_NEAR(angle_between(halfway, wanted()),
                    0.5 * angle_between(start_forward, wanted()), 1e-9);
            if (to_point) {  // the distance halfway there, by factors
                CHECK_NEAR(camera.view().distance_m,
                        std::sqrt(4e10 * camera.eye_offset(point).length()), 1e-3);
            }
            // The time up: on the point, and on it every frame from then on
            for (int frame = 25; frame < 80; frame++) {
                point += 0.01 * velocity;
                track.advance(camera, point, 0.01, to_point);
                if (frame >= 50) {
                    const Vec looked = wanted();
                    CHECK_VEC(camera.projection().forward, looked, 1e-15);
                    const double length = camera.eye_offset(point).length();
                    CHECK_NEAR(camera.view().distance_m, to_point ? length : 4e10,
                            1e-14 * length);
                    if (to_point) {  // the point at the target, as far as its angles can say
                        CHECK(camera.target_offset(point).length() < 1e-14 * length);
                    }
                }
            }
            // The eye stayed, and the roll
            CHECK_VEC(camera.eye_offset(target), eye, 1e-4);
            CHECK(camera.view().roll_rad == 0.3);
            // An eye that moves is tracked from where it is
            camera.translate({2e9, -1e9, 5e8});
            track.advance(camera, point, 0.01, to_point);
            CHECK_VEC(camera.projection().forward, wanted(), 1e-15);
        }
    }
    // Looking straight down or up, the view slides onto the point, as following would move it,
    // and nothing turns: a turn's yaw would be the point's place around the pole
    for (const Kind kind : KINDS) {
        for (const double pitch_deg : {90.0, -90.0}) {
            for (const bool to_point : {true, false}) {
                const Vec target(1e11, -2e11, 3e9);
                Camera camera(view(kind, target, 4e10, -90.0, pitch_deg), WINDOW);
                const Camera::View start = camera.view();
                Vec point = target + Vec(-3e9, 5e9, 1e9);
                const sf::Vector2<double> centre = WINDOW / 2.0;
                const sf::Vector2<double> off = window_of(camera, point) - centre;
                const Vec offset = camera.target_offset(point);
                Track track(camera);
                // Halfway through, half of the way is left
                for (int frame = 0; frame < 25; frame++) {
                    track.advance(camera, point, 0.01, to_point);
                }
                if (to_point) {
                    CHECK_VEC(camera.target_offset(point), 0.5 * offset, 1e-9 * offset.length());
                }
                else {
                    const sf::Vector2<double> left = window_of(camera, point) - centre;
                    CHECK_NEAR((left - 0.5 * off).length(), 0.0, 1e-9 * off.length());
                }
                // The time up: on the point, also as it moves on
                const Vec velocity(2e9, 1e9, -5e8);  // a second
                for (int frame = 25; frame < 80; frame++) {
                    if (frame >= 50) {
                        point += 0.01 * velocity;
                    }
                    track.advance(camera, point, 0.01, to_point);
                    if (frame >= 50 && to_point) {
                        CHECK(camera.target_offset(point).length() < 1e-5);
                    }
                    if (frame >= 50) {
                        CHECK_NEAR((window_of(camera, point) - centre).length(), 0.0, 1e-9);
                    }
                }
                // The angles and the distance as they were, to the bit
                CHECK(camera.view().yaw_rad == start.yaw_rad);
                CHECK(camera.view().pitch_rad == start.pitch_rad);
                CHECK(camera.view().roll_rad == start.roll_rad);
                CHECK(camera.view().distance_m == start.distance_m);
                // Turned off the pole by a drag, the camera tracks by turning about its eye again
                camera.orbit({0.0, pitch_deg > 0.0 ? -60.0 : 60.0});
                CHECK(std::abs(camera.view().pitch_rad) < 89.0 * DEG);
                const Vec eye = camera.eye_offset(target);
                point += Vec(4e9, -2e9, 1e9);
                track.advance(camera, point, 0.01, to_point);
                const Vec to = -camera.eye_offset(point);
                CHECK_VEC(camera.projection().forward, to / to.length(), 1e-15);
                CHECK_VEC(camera.eye_offset(target), eye, 1e-4);
            }
        }
    }
    // Straight behind: no way round is the shorter, so the view stays, then looks at it
    const Vec target(1e9, 2e9, 3e9);
    Camera camera(view(Kind::PERSPECTIVE, target, 1e8, 0.0, 0.0), WINDOW);
    const Vec forward = camera.projection().forward;
    const Vec behind = target - 2e8 * forward + -1e8 * forward;
    Track track(camera);
    track.advance(camera, behind, 0.5 * duration, true);
    CHECK_VEC(camera.projection().forward, forward, 1e-15);
    track.advance(camera, behind, 0.6 * duration, true);
    CHECK_VEC(camera.projection().forward, -forward, 1e-15);
    CHECK_NEAR(camera.view().distance_m, 2e8, 1e-6);
    // At the eye: nowhere to look
    Camera centred(view(Kind::PERSPECTIVE, {}, 1e8, 0.0, 0.0), WINDOW);
    CHECK(centred.eye_offset({1e8, 0.0, 0.0}) == Vec());
    Track on_eye(centred);
    on_eye.advance(centred, {1e8, 0.0, 0.0}, 1.0, true);
    CHECK(centred.view().yaw_rad == 0.0 && centred.view().pitch_rad == 0.0);
    CHECK(centred.view().distance_m == 1e8 && centred.view().target == Vec());
}

// A drag taken in gradually: each frame the share 1 - e^(-dt / DRAG_EASE_TIME) of what is left,
// all of it in the end, the same whatever the frames' times; motion added on the way is taken
// in too; what is left under DRAG_REST_PX goes at once; cleared, nothing more comes
void test_drag() {
    using namespace Constants::Graphics;
    const double tau = std::chrono::duration<double>(DRAG_EASE_TIME).count();
    using Px = sf::Vector2<double>;
    Drag drag;
    CHECK(drag.take(0.01) == Px());
    drag.add({100.0, -40.0});
    const Px first = drag.take(0.01);
    CHECK_VEC(Vec(first.x, first.y, 0.0),
            (1.0 - std::exp(-0.01 / tau)) * Vec(100.0, -40.0, 0.0), 1e-12);
    Px total = first;
    for (int frame = 0; frame < 50; frame++) {
        total += drag.take(0.01);
    }
    CHECK_NEAR(total.x, 100.0, 1e-12);
    CHECK_NEAR(total.y, -40.0, 1e-12);
    CHECK(drag.take(0.01) == Px());
    // Frame rates: what has been taken in after 40 ms
    std::vector<double> taken;
    for (const int frames : {2, 40}) {
        Drag paced;
        paced.add({100.0, 0.0});
        double sum = 0.0;
        for (int frame = 0; frame < frames; frame++) {
            sum += paced.take(0.04 / frames).x;
        }
        taken.push_back(sum);
    }
    CHECK_NEAR(taken[0], taken[1], 1e-12);
    CHECK_NEAR(taken[0], 100.0 * (1.0 - std::exp(-0.04 / tau)), 1e-12);
    // A cursor moving on: every pixel of it is taken in, a little late
    Drag moving;
    double given = 0.0, got = 0.0;
    for (int frame = 0; frame < 100; frame++) {
        moving.add({3.0, 0.0});
        given += 3.0;
        got += moving.take(0.005).x;
    }
    CHECK(got < given && got > given - 3.0 * tau / 0.005 - 3.0);
    for (int frame = 0; frame < 100; frame++) {
        got += moving.take(0.005).x;
    }
    CHECK_NEAR(got, given, 1e-10);
    // Under the rest: at once; no time: nothing; cleared: nothing
    Drag small;
    small.add({0.5 * DRAG_REST_PX, 0.0});
    CHECK(small.take(1e-6).x == 0.5 * DRAG_REST_PX);
    small.add({50.0, 50.0});
    CHECK(small.take(0.0) == Px());
    small.clear();
    CHECK(small.take(0.01) == Px());
}

// How far a camera's move shifts the picture: what it showed at its target's depth, at the
// window's centre and corners, and a change of the distance as the zoom it is in orthographic
void test_shift() {
    const double half_diagonal = std::hypot(WINDOW.x, WINDOW.y) / 2.0;
    for (const Camera& camera : assorted_cameras()) {
        const Projection p = camera.projection();
        const double distance = camera.view().distance_m, scale = camera.target_scale();
        const bool perspective = camera.view().kind == Kind::PERSPECTIVE;
        CHECK(camera.shift_px(camera) == 0.0);
        // Following: across the view, every point at the target's depth moves alike
        for (const double pixels : {1e-3, 0.4, 25.0}) {
            Camera moved = camera;
            moved.move_target((pixels / scale) * (0.6 * p.right - 0.8 * p.down));
            CHECK_NEAR(moved.shift_px(camera), pixels, 1e-6 * pixels + 1e-9);
            CHECK_NEAR(camera.shift_px(moved), pixels, 1e-6 * pixels + 1e-9);
        }
        // Along it: in perspective the corners spread out, an orthographic view shows the same
        Camera nearer = camera;
        nearer.move_target(0.01 * distance * p.forward);
        CHECK_NEAR(nearer.shift_px(camera), perspective ? half_diagonal * 0.01 / 0.99 : 0.0, 1e-6);
        // Turned about the eye onto a point beside the target, as tracking turns it: the target's
        // old place moves from the centre by the focal length times the angle's tangent, the
        // corners farther in perspective (by 1 / cos^2 of their angle from the axis at most), and
        // with the horizon kept level the picture also rolls by the angle times the pitch's
        // tangent
        const double angle = 1e-3, focal = scale * distance;
        const double pitch = camera.view().pitch_rad;
        Camera turned = camera;
        turned.aim(std::cos(angle) * p.forward + std::sin(angle) * p.right, distance);
        const double centre = focal * (perspective ? std::tan(angle) : std::sin(angle));
        if (std::abs(std::cos(pitch)) > 0.1) {
            const double corners = perspective ? 1.0 + std::pow(half_diagonal / focal, 2) : 1.0;
            CHECK(turned.shift_px(camera) >= centre - 1e-6);
            CHECK(turned.shift_px(camera)
                    <= corners * centre + half_diagonal * angle * std::abs(std::tan(pitch)) + 0.02);
        }
        else {
            // From straight above or below the yaw comes from where the new direction is around
            // the pole, whatever it was: the picture spins (which is why Track slides there)
            CHECK(turned.shift_px(camera) > 100.0);
        }
        // The distance alone, about the eye: nothing moves in perspective, but it counts as the
        // zoom it is in orthographic, the corner's move
        Camera scaled = camera;
        CHECK(scaled.scale_distance(1.002));
        CHECK_NEAR(scaled.shift_px(camera), half_diagonal * 0.002, perspective ? 1e-6 : 1e-3);
        // Turned away: what it showed is behind it, in perspective
        Camera away = camera;
        away.aim(-1.0 * p.forward, distance);
        CHECK(!perspective || std::isinf(away.shift_px(camera)));
        CHECK(away.shift_px(camera) > 1e3);
    }
    // Next to a body far from the origin: a nanometre's move at 100 um, a hundredth of a pixel,
    // of points that the coordinates' rounding there (30 um) puts up to a third nearer the eye
    for (const Kind kind : KINDS) {
        const Camera camera(view(kind, {1.4e11, -3e10, 2e9}, 1e-4, 30.0, 40.0), WINDOW);
        Camera moved = camera;
        moved.move_target(1e-9 * camera.projection().right);
        const double pixels = 1e-9 * camera.target_scale();
        CHECK(moved.shift_px(camera) >= 0.999 * pixels && moved.shift_px(camera) <= 1.5 * pixels);
    }
    // A camera gone non-finite has moved without bounds
    Camera broken(view(Kind::ORTHOGRAPHIC, {}, 1e9, 30.0, 40.0), WINDOW);
    const Camera whole = broken;
    broken.move_target({std::numeric_limits<double>::quiet_NaN(), 0.0, 0.0});
    CHECK(!(broken.shift_px(whole) <= 1e300));
}

// A camera that follows or tracks bodies keeps the trails on screen while it barely moves: by its
// drift over the time they fade in
void test_steady() {
    using namespace Constants::Graphics;
    const auto [still, moving] = FOLLOW_STILL_PX;
    const double fade = 0.4, dt = 0.01;
    // The shift a frame that makes a drift over the fade time
    const auto shift = [&](double drift_px) { return drift_px * dt / fade; };
    Steady steady;
    CHECK(steady.holds(shift(0.01), fade, dt));  // Saturn among its rings
    CHECK(steady.holds(shift(0.99 * still), fade, dt));
    // Between the limits, as the frame before: holding
    CHECK(steady.holds(shift(0.5 * (still + moving)), fade, dt));
    CHECK(steady.holds(shift(0.99 * moving), fade, dt));
    CHECK(!steady.holds(shift(1.01 * moving), fade, dt));
    // and not holding, down to the lower limit
    CHECK(!steady.holds(shift(0.5 * (still + moving)), fade, dt));
    CHECK(!steady.holds(shift(1.01 * still), fade, dt));
    CHECK(steady.holds(shift(0.99 * still), fade, dt));
    // A fresh one starts from the lower limit
    Steady fresh;
    CHECK(!fresh.holds(shift(0.5 * (still + moving)), fade, dt));
    // The same drift at any frame rate: the shift a frame over the frame's time
    for (const double frame : {0.002, 0.01, 0.05}) {
        Steady paced;
        CHECK(paced.holds(0.99 * still * frame / fade, fade, frame));
        CHECK(!Steady().holds(1.01 * still * frame / fade, fade, frame));
    }
    // Longer trails take a slower camera
    CHECK(Steady().holds(shift(0.9 * still), fade, dt));
    CHECK(!Steady().holds(shift(0.9 * still), 2.0 * fade, dt));
    // No move holds whatever the times, and so do trails that are off; a move in no time doesn't
    CHECK(Steady().holds(0.0, fade, dt) && Steady().holds(0.0, fade, 0.0));
    CHECK(Steady().holds(0.0, 0.0, 0.0));
    CHECK(Steady().holds(100.0, 0.0, dt));
    CHECK(!Steady().holds(1e-9, fade, 0.0));
    // A body gone non-finite moves the camera nowhere it can show: the trails restart
    CHECK(!Steady().holds(std::numeric_limits<double>::quiet_NaN(), fade, dt));
}

// Going to a point that moves meanwhile: eased from where the target was relative to it onto it,
// the distance by equal factors, at rest at both ends, and there exactly after GO_TO_TIME
void test_go_to() {
    using namespace Constants::Graphics;
    const double duration = std::chrono::duration<double>(GO_TO_TIME).count();
    for (const Kind kind : KINDS) {
        Camera camera(view(kind, {1e11, -2e11, 3e9}, 4e10, 30.0, 10.0), WINDOW);
        Vec point(1.4e11, -2.2e11, 1e9);
        const Vec offset = camera.target_offset(point);
        const Vec velocity(3e4, 1e4, 0.0);
        GoTo go_to(camera, point, 1e8);
        const int frames = 100;
        const double dt = duration / frames;
        std::vector<double> shares;  // of the offset left
        for (int frame = 1; frame <= frames; frame++) {
            point += velocity * dt;
            const bool going = go_to.advance(camera, point, dt);
            CHECK(going == (frame < frames));
            shares.push_back(camera.target_offset(point).dot(offset) / offset.lengthSquared());
            const double s = 1.0 - shares.back();
            CHECK_NEAR(std::log(camera.view().distance_m),
                    std::log(4e10) + s * (std::log(1e8) - std::log(4e10)), 1e-9);
        }
        // Eased: slow at both ends, half way at half time, monotonic
        CHECK(shares[0] > 0.999);
        CHECK_NEAR(shares[frames / 2 - 1], 0.5, 1e-9);
        CHECK(shares[frames - 2] < 1e-3 && shares[frames - 1] == 0.0);
        CHECK(std::is_sorted(shares.rbegin(), shares.rend()));
        CHECK(camera.target_offset(point) == Vec() && camera.view().distance_m == 1e8);
        CHECK_VEC(window_of(camera, point), WINDOW / 2.0, 1e-9);
        // A frame past the end changes nothing
        CHECK(!go_to.advance(camera, point, 1.0));
        CHECK(camera.target_offset(point) == Vec() && camera.view().distance_m == 1e8);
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
        // The view axis, wherever the position is
        CHECK(projection.line_of_sight({12.0, y, 19.0}) == projection.forward);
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
    // From the eye towards a position, behind the eye too, and none at the eye
    CHECK_VEC(projection.line_of_sight({3.0, 4.0, 0.0}), Vec(0.6, 0.8, 0.0), 1e-15);
    CHECK_VEC(projection.line_of_sight({0.0, -2.0, 0.0}), Vec(0.0, -1.0, 0.0), 1e-15);
    CHECK_VEC(projection.line_of_sight({1e20, 0.0, 1e20}), Vec(1.0, 0.0, 1.0) / std::sqrt(2.0),
            1e-15);
    CHECK(projection.line_of_sight({}) == Vec());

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

// Segments clipped to a box: inside, across one edge or two, along an edge, and outside
void test_clip_segment() {
    using Point = sf::Vector2<double>;
    const Point lo(0.0, 0.0), hi(100.0, 50.0);
    const auto clipped = [&](Point a, Point b, double t0, double t1) {
        const auto part = clip_segment(a, b, lo, hi);
        return part && std::abs(part->first - t0) < 1e-15 && std::abs(part->second - t1) < 1e-15;
    };
    CHECK(clipped({10.0, 10.0}, {90.0, 40.0}, 0.0, 1.0));
    CHECK(clipped({-100.0, 10.0}, {100.0, 10.0}, 0.5, 1.0));
    CHECK(clipped({50.0, 100.0}, {50.0, -100.0}, 0.25, 0.5));
    CHECK(clipped({-50.0, 25.0}, {50.0, 75.0}, 0.5, 0.5));  // through the corner (0, 50)
    CHECK(clipped({0.0, -10.0}, {0.0, 10.0}, 0.5, 1.0));    // along the left edge
    CHECK(!clip_segment({-10.0, 10.0}, {-1.0, 40.0}, lo, hi));
    CHECK(!clip_segment({-10.0, 50.0}, {10.0, 70.0}, lo, hi));  // past the corner
    CHECK(!clip_segment({-1.0, 60.0}, {-1.0, 60.0}, lo, hi));
}
}  // namespace


int main() {
    Log::verbosity = Log::Verbosity::WARNING;
    test_orthographic();
    test_perspective();
    test_frustum();
    test_clip_segment();
    test_camera_projection();
    test_pan_and_dolly();
    test_orbit();
    test_near_plane();
    test_switch_projection();
    test_reset_top_view_and_resize();
    test_following();
    test_projection_origin();
    test_look();
    test_translate();
    test_scale_distance();
    test_framing();
    test_flight();
    test_roll();
    test_aim();
    test_flight_roll();
    test_track();
    test_drag();
    test_shift();
    test_steady();
    test_go_to();
    return Check::result();
}
