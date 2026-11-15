#include "Camera/Motion.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <limits>
#include <numbers>

#include "Constants/Constants.hpp"

using Vec = Projection::Vec;

namespace {
// The share of GO_TO_TIME that has elapsed, at most 1
double go_to_share(double elapsed_s) {
    return std::min(elapsed_s / std::chrono::duration<double>(Constants::Graphics::GO_TO_TIME)
                                        .count(),
            1.0);
}

// At rest at both ends
double smoothstep(double t) {
    return t * t * (3.0 - 2.0 * t);
}

// The unit vector the share `s` of the way round the great circle from `a` to `b`, both unit: `a`
// until the end between opposite ones, which no way round is the shorter of
Vec slerp(Vec a, Vec b, double s) {
    const double sine = a.cross(b).length();
    if (!(sine > 1e-12)) {
        return s < 1.0 && a.dot(b) < 0.0 ? a : b;
    }
    const double angle = std::atan2(sine, a.dot(b));
    return (std::sin((1.0 - s) * angle) * a + std::sin(s * angle) * b) / sine;
}
}  // namespace


void Flight::set_key(Key key, bool held) {
    this->held[static_cast<size_t>(key)] = held;
}

void Flight::release_keys() {
    held = {};
}

void Flight::stop() {
    velocity = {};
    roll_rate = 0.0;
}

bool Flight::is_held(Key key) const {
    return held[static_cast<size_t>(key)];
}

double Flight::speed() const {
    using namespace Constants::Graphics;
    return FLIGHT_SPEED * (is_held(Key::FAST) ? FLIGHT_FAST_FACTOR : 1.0);
}

// With the keys' velocity w and the time constant tau, v(t) = w + (v0 - w) e^(-t / tau), which
// moves the camera by w dt + (v0 - w) tau (1 - e^(-dt / tau)) in dt; the roll's rate likewise.
// Levelling, the roll x and its rate v are a critically damped spring's of the rate k:
// x(t) = (x0 + (v0 + k x0) t) e^(-k t), v(t) = (v0 - k (v0 + k x0) t) e^(-k t).
bool Flight::advance(Camera& camera, double dt_s) {
    using namespace Constants::Graphics;
    const auto axis = [this](Key plus, Key minus) {
        return (is_held(plus) ? 1.0 : 0.0) - (is_held(minus) ? 1.0 : 0.0);
    };
    const Vec wanted = speed()
                       * Vec(axis(Key::RIGHT, Key::LEFT), axis(Key::DOWN, Key::UP),
                               axis(Key::FORWARD, Key::BACK));
    const double wanted_roll = FLIGHT_ROLL_RATE * axis(Key::ROLL_LEFT, Key::ROLL_RIGHT);
    const double roll = camera.view().roll_rad;
    const bool levelling = is_held(Key::ROLL_LEFT) && is_held(Key::ROLL_RIGHT) && roll != 0.0;
    if (wanted == Vec() && velocity == Vec() && wanted_roll == 0.0 && roll_rate == 0.0
            && !levelling) {
        return false;
    }
    const double tau = std::chrono::duration<double>(FLIGHT_EASE_TIME).count();
    const double decay = std::exp(-dt_s / tau);
    const Vec moved = dt_s * wanted + tau * (1.0 - decay) * (velocity - wanted);
    velocity = wanted + decay * (velocity - wanted);
    const double stop_speed = FLIGHT_STOP_FRACTION * FLIGHT_SPEED;
    if (wanted == Vec() && velocity.lengthSquared() < stop_speed * stop_speed) {
        velocity = {};
    }
    const double stop_rate = FLIGHT_STOP_FRACTION * FLIGHT_ROLL_RATE;
    double rolled;
    if (levelling) {
        const double pull = roll_rate + FLIGHT_LEVEL_RATE * roll;
        const double spring_decay = std::exp(-FLIGHT_LEVEL_RATE * dt_s);
        const double level_roll = (roll + pull * dt_s) * spring_decay;
        roll_rate = (roll_rate - FLIGHT_LEVEL_RATE * pull * dt_s) * spring_decay;
        rolled = level_roll - roll;
        if (std::abs(roll_rate) < stop_rate
                && FLIGHT_LEVEL_RATE * std::abs(level_roll) < stop_rate) {
            rolled = -roll;  // level, exactly
            roll_rate = 0.0;
        }
    }
    else {
        rolled = dt_s * wanted_roll + tau * (1.0 - decay) * (roll_rate - wanted_roll);
        roll_rate = wanted_roll + decay * (roll_rate - wanted_roll);
        if (wanted_roll == 0.0 && std::abs(roll_rate) < stop_rate) {
            roll_rate = 0.0;
        }
    }
    if (moved != Vec()) {
        camera.translate(camera.view().distance_m * moved);
    }
    if (rolled != 0.0) {
        camera.roll(rolled);
    }
    return moved != Vec() || rolled != 0.0;
}

GoTo::GoTo(const Camera& camera, Vec point, double distance_m)
        : start_offset(camera.target_offset(point)), start_distance_m(camera.view().distance_m),
          end_distance_m(distance_m) {}

bool GoTo::advance(Camera& camera, Vec point, double dt_s) {
    elapsed_s += dt_s;
    const double t = go_to_share(elapsed_s);
    const double s = smoothstep(t);
    camera.centre_on(point);
    camera.move_target((1.0 - s) * start_offset);
    camera.set_distance(t < 1.0
                                ? start_distance_m * std::pow(end_distance_m / start_distance_m, s)
                                : end_distance_m);
    return t < 1.0;
}

Track::Track(const Camera& camera)
        : start_forward(camera.projection().forward), start_distance_m(camera.view().distance_m) {}

void Track::advance(Camera& camera, Vec point, double dt_s, bool to_point) {
    const double share_before = share;
    elapsed_s += dt_s;
    const double t = go_to_share(elapsed_s);
    const double s = smoothstep(t);
    share = s;
    const Vec to = -camera.eye_offset(point);
    const double length_m = to.length();
    if (!(length_m > 0.0)) {
        return;
    }
    if (std::abs(std::abs(camera.view().pitch_rad) - std::numbers::pi / 2.0)
            < Constants::Graphics::CAMERA_POLE_RAD) {
        // The slide that would centre the point, of which the share left shrinks as 1 - s does
        const Vec forward = camera.projection().forward;
        const Vec slide = to_point ? -camera.target_offset(point) : to - to.dot(forward) * forward;
        const double left = s < 1.0 ? (1.0 - s) / (1.0 - share_before) : 0.0;
        camera.move_target((1.0 - left) * slide);
        return;
    }
    const Vec wanted = to / length_m;
    camera.aim(t < 1.0 ? slerp(start_forward, wanted, s) : wanted,
            !to_point ? camera.view().distance_m
            : t < 1.0 ? start_distance_m * std::pow(length_m / start_distance_m, s)
                      : length_m);
}

void Drag::add(sf::Vector2<double> motion_px) {
    held_px += motion_px;
}

sf::Vector2<double> Drag::take(double dt_s) {
    using namespace Constants::Graphics;
    const double tau = std::chrono::duration<double>(DRAG_EASE_TIME).count();
    sf::Vector2<double> taken = (1.0 - std::exp(-dt_s / tau)) * held_px;
    held_px -= taken;
    if (held_px.lengthSquared() < DRAG_REST_PX * DRAG_REST_PX) {
        taken += held_px;
        held_px = {};
    }
    return taken;
}

void Drag::clear() {
    held_px = {};
}

bool Steady::holds(double shift_px, double fade_s, double dt_s) {
    using namespace Constants::Graphics;
    // The camera's drift over a trail's life, at this frame's pace. A shift in no time has no
    // pace to go by, and counts as a move.
    const double drift_px = shift_px == 0.0 ? 0.0
                            : dt_s > 0.0  ? shift_px * fade_s / dt_s
                                          : std::numeric_limits<double>::infinity();
    held = drift_px <= (held ? FOLLOW_STILL_PX.second : FOLLOW_STILL_PX.first);
    return held;
}
