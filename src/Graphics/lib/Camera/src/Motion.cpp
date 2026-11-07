#include "Camera/Motion.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>

#include "Constants/Constants.hpp"

using Vec = Projection::Vec;


void Flight::set_key(Key key, bool held) {
    this->held[static_cast<size_t>(key)] = held;
}

void Flight::release_keys() {
    held = {};
}

void Flight::stop() {
    velocity = {};
}

bool Flight::is_held(Key key) const {
    return held[static_cast<size_t>(key)];
}

double Flight::cruise_speed() const {
    using namespace Constants::Graphics;
    return FLIGHT_SPEED * std::pow(FLIGHT_SPEED_STEP, speed_steps);
}

double Flight::speed() const {
    return cruise_speed()
           * (is_held(Key::FAST) ? Constants::Graphics::FLIGHT_FAST_FACTOR : 1.0);
}

bool Flight::change_speed(int steps) {
    using Constants::Graphics::FLIGHT_SPEED_STEPS_MAX;
    const int changed = std::clamp(speed_steps + steps, -FLIGHT_SPEED_STEPS_MAX,
            FLIGHT_SPEED_STEPS_MAX);
    if (changed == speed_steps) {
        return false;
    }
    speed_steps = changed;
    return true;
}

// With the keys' velocity w and the time constant tau, v(t) = w + (v0 - w) e^(-t / tau), which
// moves the camera by w dt + (v0 - w) tau (1 - e^(-dt / tau)) in dt
bool Flight::advance(Camera& camera, double dt_s) {
    using namespace Constants::Graphics;
    const auto axis = [this](Key plus, Key minus) {
        return (is_held(plus) ? 1.0 : 0.0) - (is_held(minus) ? 1.0 : 0.0);
    };
    const Vec wanted = speed()
                       * Vec(axis(Key::RIGHT, Key::LEFT), axis(Key::DOWN, Key::UP),
                               axis(Key::FORWARD, Key::BACK));
    if (wanted == Vec() && velocity == Vec()) {
        return false;
    }
    const double tau = std::chrono::duration<double>(FLIGHT_EASE_TIME).count();
    const double decay = std::exp(-dt_s / tau);
    const Vec moved = dt_s * wanted + tau * (1.0 - decay) * (velocity - wanted);
    velocity = wanted + decay * (velocity - wanted);
    const double stop_speed = FLIGHT_STOP_FRACTION * cruise_speed();
    if (wanted == Vec() && velocity.lengthSquared() < stop_speed * stop_speed) {
        velocity = {};
    }
    if (moved == Vec()) {
        return false;
    }
    camera.translate(camera.view().distance_m * moved);
    return true;
}

GoTo::GoTo(const Camera& camera, Vec point, double distance_m)
        : start_offset(camera.target_offset(point)), start_distance_m(camera.view().distance_m),
          end_distance_m(distance_m) {}

// Smoothstep: at rest at both ends
bool GoTo::advance(Camera& camera, Vec point, double dt_s) {
    elapsed_s += dt_s;
    const double t =
            std::min(elapsed_s / std::chrono::duration<double>(Constants::Graphics::GO_TO_TIME)
                                         .count(),
                    1.0);
    const double s = t * t * (3.0 - 2.0 * t);
    camera.centre_on(point);
    camera.move_target((1.0 - s) * start_offset);
    camera.set_distance(t < 1.0
                                ? start_distance_m * std::pow(end_distance_m / start_distance_m, s)
                                : end_distance_m);
    return t < 1.0;
}
