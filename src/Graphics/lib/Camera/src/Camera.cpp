#include "Camera/Camera.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

#include "Constants/Constants.hpp"

using Vec = Projection::Vec;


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

Projection Camera::projection() const {
    const double cos_pitch = std::cos(current.pitch_rad), sin_pitch = std::sin(current.pitch_rad);
    const double cos_yaw = std::cos(current.yaw_rad), sin_yaw = std::sin(current.yaw_rad);
    const Vec forward(-cos_pitch * cos_yaw, -cos_pitch * sin_yaw, -sin_pitch);
    const Vec right(-sin_yaw, cos_yaw, 0.0);
    const double focal = focal_px();
    const bool perspective = current.kind == Projection::Kind::PERSPECTIVE;
    return {.kind = current.kind, .eye = current.target - current.distance_m * forward,
            .right = right, .down = forward.cross(right), .forward = forward,
            .scale = perspective ? focal : focal / current.distance_m, .axis_px = size / 2.0,
            .near_m = Constants::Graphics::CAMERA_NEAR_FRACTION * current.distance_m,
            .reference_scale = focal / current.distance_m};
}

// Right moves the eye towards window left, so that what is in front of the target follows the
// cursor, and down raises it
void Camera::orbit(sf::Vector2<double> drag_px) {
    using Constants::Graphics::CAMERA_TURN_RAD_PER_PX;
    constexpr double PI = std::numbers::pi;
    current.yaw_rad =
            std::remainder(current.yaw_rad - CAMERA_TURN_RAD_PER_PX * drag_px.x, 2.0 * PI);
    current.pitch_rad = std::clamp(current.pitch_rad + CAMERA_TURN_RAD_PER_PX * drag_px.y,
            -PI / 2.0, PI / 2.0);
}

void Camera::pan(sf::Vector2<double> drag_px) {
    const Projection projection = this->projection();
    current.target -= (drag_px.x * projection.right + drag_px.y * projection.down)
                      / projection.reference_scale;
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
    const Vec under_cursor = current.target
                             + (offset_px.x * projection.right + offset_px.y * projection.down)
                                       / projection.reference_scale;
    current.target = under_cursor + k * (current.target - under_cursor);
    current.distance_m = distance_m;
    return true;
}

void Camera::move_target(Vec offset) {
    current.target += offset;
}

void Camera::centre_on(Vec point) {
    current.target = point;
}

void Camera::top_view() {
    current.pitch_rad = std::numbers::pi / 2.0;
}

void Camera::reset() {
    current = initial;
}

void Camera::set_projection(Projection::Kind kind) {
    current.kind = kind;
}

void Camera::resize(sf::Vector2<double> window_size) {
    size = window_size;
}
