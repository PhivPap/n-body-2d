#include <cmath>
#include <numbers>

#include "Camera/Camera.hpp"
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

    camera.top_view();
    const Camera::View& top = camera.view();
    CHECK(top.pitch_rad == PI / 2.0 && top.kind == Kind::ORTHOGRAPHIC);
    CHECK_NEAR(top.yaw_rad, 120.0 * DEG - 120.0 * Constants::Graphics::CAMERA_TURN_RAD_PER_PX,
            1e-15);
    CHECK_VEC(camera.projection().forward, Vec(0.0, 0.0, -1.0), 1e-15);

    camera.reset();
    const Camera::View& reset = camera.view();
    CHECK(reset.kind == start.kind && reset.target == start.target);
    CHECK(reset.distance_m == start.distance_m && reset.yaw_rad == start.yaw_rad);
    CHECK(reset.pitch_rad == start.pitch_rad && reset.fov_rad == start.fov_rad);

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
    return Check::result();
}
