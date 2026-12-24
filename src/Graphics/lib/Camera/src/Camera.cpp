#include "Camera/Camera.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>

#include "Constants/Constants.hpp"

using Vec = Projection::Vec;

namespace {
// a + b = sum + error exactly, whatever their sizes (Knuth's TwoSum)
double two_sum(double a, double b, double& error) {
    const double sum = a + b;
    const double b_part = sum - a;
    error = (a - (sum - b_part)) + (b - b_part);
    return sum;
}
}  // namespace


Camera::Camera(const View& initial, sf::Vector2<double> window_size)
        : initial(initial), current(initial), size(window_size) {}

const Camera::View& Camera::view() const {
    return current;
}

sf::Vector2<double> Camera::window_size() const {
    return size;
}

double Camera::focal_px() const {
    return size.y / 2.0 / std::tan(current.fov_rad / 2.0);
}

double Camera::target_scale() const {
    return focal_px() / current.distance_m;
}

Vec Camera::eye_direction() const {
    const double cos_pitch = std::cos(current.pitch_rad);
    return {cos_pitch * std::cos(current.yaw_rad), cos_pitch * std::sin(current.yaw_rad),
            std::sin(current.pitch_rad)};
}

// The eye from the target, or in world coordinates where their rounding (half an ulp) moves what
// is at the target's depth by at most CAMERA_ROUNDING_MAX_PX: the bodies' projection then has no
// origin to subtract. In world coordinates the target and the eye's offset from it are summed
// before the rounding kept apart, so that a target far beyond the eye (a long distance scaled
// about it, keep_eye()) still places the eye: the offset cancels the target exactly there.
Projection Camera::projection() const {
    const Vec forward = -eye_direction();
    // Unrolled, window right is level; rolled counter-clockwise, it turns towards window up
    const Vec level(-std::sin(current.yaw_rad), std::cos(current.yaw_rad), 0.0);
    const Vec right = current.roll_rad == 0.0 ? level
                                              : std::cos(current.roll_rad) * level
                                                        - std::sin(current.roll_rad)
                                                                  * forward.cross(level);
    const double focal = focal_px();
    const bool perspective = current.kind == Projection::Kind::PERSPECTIVE;
    const Vec offset = -current.distance_m * forward;
    const Vec eye = target_error + offset;
    const Vec eye_world = (current.target + offset) + target_error;
    const auto ulp = [](double x) {
        return std::nextafter(std::abs(x), std::numeric_limits<double>::infinity()) - std::abs(x);
    };
    const bool in_world = 0.5 * std::max({ulp(eye_world.x), ulp(eye_world.y), ulp(eye_world.z)})
                                  * focal / current.distance_m
                          <= Constants::Graphics::CAMERA_ROUNDING_MAX_PX;
    return {.kind = current.kind, .origin = in_world ? Vec() : current.target,
            .eye = in_world ? eye_world : eye, .right = right, .down = forward.cross(right),
            .forward = forward,
            .scale = perspective ? focal : focal / current.distance_m, .axis_px = size / 2.0,
            .near_m = Constants::Graphics::CAMERA_NEAR_FRACTION * current.distance_m,
            .reference_scale = focal / current.distance_m};
}

Vec Camera::target_offset(Vec point) const {
    return (current.target - point) + target_error;
}

Vec Camera::eye_offset(Vec point) const {
    return target_offset(point) + current.distance_m * eye_direction();
}

// A sphere of radius R at the distance d from the eye shows its outline at R / sqrt(d^2 - R^2)
// times the focal length from the centre in perspective, and at R / d times it in orthographic
double Camera::framing_distance(double radius_m) const {
    using Constants::Graphics::CAMERA_DISTANCE_RANGE;
    const double q = Constants::Graphics::FRAME_FILL * std::min(size.x, size.y) / 2.0 / focal_px();
    const double distance_m = current.kind == Projection::Kind::PERSPECTIVE
                                      ? radius_m * std::sqrt(1.0 + 1.0 / (q * q))
                                      : radius_m / q;
    return std::clamp(distance_m, CAMERA_DISTANCE_RANGE.first, CAMERA_DISTANCE_RANGE.second);
}

double Camera::shift_px(const Camera& from) const {
    const Projection before = from.projection(), after = projection();
    const sf::Vector2<double> half = 0.5 * from.size;
    const double per_px = 1.0 / from.target_scale();
    double shift = std::hypot(half.x, half.y)
                   * std::abs(current.distance_m / from.current.distance_m - 1.0);
    for (const sf::Vector2<double> corner : {sf::Vector2<double>(0.0, 0.0), {-1.0, -1.0},
                 {1.0, -1.0}, {-1.0, 1.0}, {1.0, 1.0}}) {
        const Vec point = from.current.target + (corner.x * half.x * per_px) * before.right
                          + (corner.y * half.y * per_px) * before.down;
        if (!after.in_front(point)) {
            return std::numeric_limits<double>::infinity();
        }
        const Vec was = before.to_window(point), is = after.to_window(point);
        const double moved = std::hypot(is.x - was.x, is.y - was.y);
        if (!(moved <= shift)) {  // a NaN too
            shift = moved;
        }
    }
    return shift;
}

// Right moves the eye towards window left around the target, so that what is in front of it
// follows the cursor, and down raises it: the view turns right and down. The drag is along the
// window's axes, which a roll turns from the level ones that the yaw and the pitch turn about.
void Camera::turn(sf::Vector2<double> drag_px) {
    using Constants::Graphics::CAMERA_TURN_RAD_PER_PX;
    constexpr double PI = std::numbers::pi;
    const double cos_roll = std::cos(current.roll_rad), sin_roll = std::sin(current.roll_rad);
    const sf::Vector2<double> level(cos_roll * drag_px.x + sin_roll * drag_px.y,
            cos_roll * drag_px.y - sin_roll * drag_px.x);
    current.yaw_rad = std::remainder(current.yaw_rad - CAMERA_TURN_RAD_PER_PX * level.x, 2.0 * PI);
    current.pitch_rad = std::clamp(current.pitch_rad + CAMERA_TURN_RAD_PER_PX * level.y,
            -PI / 2.0, PI / 2.0);
}

void Camera::orbit(sf::Vector2<double> drag_px) {
    turn(drag_px);
}

// The eye is at target + distance * direction, a product that projection() rounds the same way:
// the target moves by the old one and back by the new one, sums that move_target() keeps
// exactly, so that the eye is where it was to the last bit of its coordinates, however long the
// distance (a single move by their difference left it 1e-16 of the distance off each time,
// which a distance 1e42 times the Solar System's size made the whole of it)
void Camera::keep_eye(Vec direction_before, double distance_before_m) {
    move_target(distance_before_m * direction_before);
    move_target(-current.distance_m * eye_direction());
}

void Camera::look(sf::Vector2<double> drag_px) {
    const Vec before = eye_direction();
    turn(drag_px);
    keep_eye(before, current.distance_m);
}

// The eye is at the azimuth and the elevation of the opposite direction from the target
void Camera::aim(Vec forward, double distance_m) {
    const Vec before = eye_direction();
    const double before_m = current.distance_m;
    const double level = std::hypot(forward.x, forward.y);
    current.pitch_rad = std::atan2(-forward.z, level);
    if (level > 0.0) {
        current.yaw_rad = std::atan2(-forward.y, -forward.x);
    }
    set_distance(distance_m);
    keep_eye(before, before_m);
}

void Camera::pan(sf::Vector2<double> drag_px) {
    const Projection projection = this->projection();
    move_target(-(drag_px.x * projection.right + drag_px.y * projection.down)
                / projection.reference_scale);
}

// The point P under the cursor at the target's depth is at the target plus the cursor's offset
// from the window's centre over the target's scale. With the target at P + k (target - P) and the
// distance k times as large, the eye is at P + k (eye - P), on the cursor's ray, so perspective
// keeps whatever is on it under the cursor. So does orthographic: P's offset from the eye across
// the view grows k times, as the scale, the focal length over the distance, shrinks, and points
// under the cursor share that offset.
bool Camera::dolly(double steps, sf::Vector2<double> cursor_px) {
    using namespace Constants::Graphics;
    const double k = std::pow(ZOOM_FACTOR, -steps);
    const double distance_m = k * current.distance_m;
    if (!(distance_m >= CAMERA_DISTANCE_RANGE.first
                && distance_m <= CAMERA_DISTANCE_RANGE.second)) {
        return false;
    }
    const Projection projection = this->projection();
    const sf::Vector2<double> offset_px = cursor_px - projection.axis_px;
    const Vec to_cursor = (offset_px.x * projection.right + offset_px.y * projection.down)
                          / projection.reference_scale;
    move_target((1.0 - k) * to_cursor);
    current.distance_m = distance_m;
    return true;
}

// The rounding of each coordinate's sum goes into the error, and the error into the coordinate
// once it reaches half an ulp of it
void Camera::move_target(Vec offset) {
    const auto add = [](double& sum, double& error, double offset) {
        double rounding = 0.0;
        const double moved = two_sum(sum, offset, rounding);
        sum = two_sum(moved, error + rounding, error);
    };
    add(current.target.x, target_error.x, offset.x);
    add(current.target.y, target_error.y, offset.y);
    add(current.target.z, target_error.z, offset.z);
}

void Camera::translate(Vec camera_offset) {
    const Projection projection = this->projection();
    move_target(camera_offset.x * projection.right + camera_offset.y * projection.down
                + camera_offset.z * projection.forward);
}

void Camera::centre_on(Vec point) {
    current.target = point;
    target_error = {};
}

void Camera::set_distance(double distance_m) {
    using Constants::Graphics::CAMERA_DISTANCE_RANGE;
    current.distance_m =
            std::clamp(distance_m, CAMERA_DISTANCE_RANGE.first, CAMERA_DISTANCE_RANGE.second);
}

bool Camera::scale_distance(double factor) {
    using Constants::Graphics::CAMERA_DISTANCE_RANGE;
    const double distance_m = factor * current.distance_m;
    if (!(distance_m >= CAMERA_DISTANCE_RANGE.first
                && distance_m <= CAMERA_DISTANCE_RANGE.second)) {
        return false;
    }
    const double before_m = current.distance_m;
    current.distance_m = distance_m;
    keep_eye(eye_direction(), before_m);
    return true;
}

void Camera::roll(double angle_rad) {
    current.roll_rad = std::remainder(current.roll_rad + angle_rad, 2.0 * std::numbers::pi);
}

void Camera::top_view() {
    current.pitch_rad = std::numbers::pi / 2.0;
    current.roll_rad = 0.0;
}

void Camera::reset() {
    current = initial;
    target_error = {};
}

void Camera::set_view(const View& view) {
    current = view;
    target_error = {};
}

void Camera::set_projection(Projection::Kind kind) {
    current.kind = kind;
}

void Camera::resize(sf::Vector2<double> window_size) {
    size = window_size;
}
