#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "Camera/Camera.hpp"


// The camera's motions over time, which advance by each frame's time and come out the same at any
// frame rate.

// Free flight: while keys are held, the camera's eye and target move together along its axes at
// FLIGHT_SPEED camera distances a second, FLIGHT_FAST_FACTOR times that with the fast key: the
// camera's distance sets the speed, at whatever it is while flying (Camera::scale_distance()
// changes it without moving the eye). The velocity is kept along the camera's axes, so that it
// turns with the view, and eases towards the keys' exponentially, with the time constant
// FLIGHT_EASE_TIME, integrated exactly over each frame.
class Flight {
public:
    enum class Key : uint8_t { FORWARD, BACK, LEFT, RIGHT, DOWN, UP, FAST, COUNT };

    void set_key(Key key, bool held);
    // Every key released, the fast one too
    void release_keys();
    // Stopped at once: keys still held ease in again from rest
    void stop();
    // Moves `camera` by the flight of the `dt_s` seconds since the last frame; whether it moved.
    // Once every key is released, it stops below FLIGHT_STOP_FRACTION of its speed.
    bool advance(Camera& camera, double dt_s);
    // What held keys move the camera at, in its distances a second: with the fast key, if held
    double speed() const;

private:
    std::array<bool, static_cast<size_t>(Key::COUNT)> held{};
    Projection::Vec velocity{};  // along window right, down and forward, in distances a second

    bool is_held(Key key) const;
};

// Going to a point that may move meanwhile, as the selection does: in GO_TO_TIME, eased in and
// out, the target goes from where it is relative to the point onto it, and the distance from what
// it is to `distance_m`, by equal factors
class GoTo {
public:
    GoTo(const Camera& camera, Projection::Vec point, double distance_m);
    // Places `camera` `dt_s` seconds after the last frame, relative to the point where it is now;
    // false once it has arrived: centred on it exactly, at the distance
    bool advance(Camera& camera, Projection::Vec point, double dt_s);

private:
    Projection::Vec start_offset;
    double start_distance_m, end_distance_m;
    double elapsed_s = 0.0;
};
