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
// FLIGHT_EASE_TIME, integrated exactly over each frame. The roll keys turn the camera about its
// view's axis at FLIGHT_ROLL_RATE, eased alike, whatever the fast key; both held, they level it:
// its roll falls to 0 as a critically damped spring's (FLIGHT_LEVEL_RATE), from the rate it is
// rolling at, and is exactly 0 once at rest.
class Flight {
public:
    enum class Key : uint8_t {
        FORWARD, BACK, LEFT, RIGHT, DOWN, UP, ROLL_LEFT, ROLL_RIGHT, FAST, COUNT
    };

    void set_key(Key key, bool held);
    bool is_held(Key key) const;
    // Every key released, the fast one too
    void release_keys();
    // Stopped at once: keys still held ease in again from rest
    void stop();
    // Moves and rolls `camera` by the flight of the `dt_s` seconds since the last frame; whether
    // it did. Once every key is released, it stops below FLIGHT_STOP_FRACTION of its speed, and
    // of its roll rate (levelling, once its roll is as near to 0 too).
    bool advance(Camera& camera, double dt_s);
    // What held keys move the camera at, in its distances a second: with the fast key, if held
    double speed() const;

private:
    std::array<bool, static_cast<size_t>(Key::COUNT)> held{};
    Projection::Vec velocity{};  // along window right, down and forward, in distances a second
    double roll_rate = 0.0;      // counter-clockwise, radians a second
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

// Looking at a point that may move, as a tracked body does, from wherever the eye is, which may
// move too: the view turns about the eye from where it looked when the tracking started onto the
// point, in GO_TO_TIME, eased in and out, and stays on it. A camera looking straight down or up
// (within CAMERA_POLE_RAD) slides onto the point instead, as following would move it, at its
// distance and angles: a turn there takes its yaw from where the point is around the pole,
// whatever the yaw was, so that turning onto a body a pixel from the centre of a top view spun
// the picture, by half a turn for one on the far side, and on with it as it went round.
class Track {
public:
    explicit Track(const Camera& camera);
    // Aims `camera` `dt_s` seconds after the last frame. `to_point`: its target goes onto the
    // point too, the distance from what it was to the point's by equal factors, so that the
    // camera turns around the point and zooms in on it; else the distance stays as it is (in
    // flight, where it sets the speed), and a slide only brings the point onto the view's axis.
    // With the eye at the point, the camera stays as it is.
    void advance(Camera& camera, Projection::Vec point, double dt_s, bool to_point);

private:
    Projection::Vec start_forward;
    double start_distance_m;
    double elapsed_s = 0.0;
    double share = 0.0;  // of the way there, eased, as of the last frame
};

// A drag of the view taken in gradually: each frame it gives out the share
// 1 - e^(-dt / DRAG_EASE_TIME) of the cursor's motion it still holds, the same in all whatever
// the frames' times, so that the jitter of a hand's small movements doesn't show in the view, and
// what is left under DRAG_REST_PX at once
class Drag {
public:
    void add(sf::Vector2<double> motion_px);  // the cursor's, since the last frame
    // What the view takes of it `dt_s` seconds after the last frame
    sf::Vector2<double> take(double dt_s);
    void clear();

private:
    sf::Vector2<double> held_px{};
};

// Whether a camera that follows or tracks bodies is steady enough for the trails on screen. They
// were drawn from where the camera was, so once it has moved they are no longer where the bodies'
// trails would be. But while the picture moves at most FOLLOW_STILL_PX.first pixels in the time a
// trail takes to fade, both are the same picture: Saturn among its rings drifts a hundredth of a
// pixel in their trails' 0.4 s, and restarted every frame its ring particles had no trails at
// all. From .second on they don't hold; in between it is as the frame before, so that a drift
// near the limit doesn't make them come and go.
class Steady {
public:
    // Whether the trails on screen still hold: the picture moved `shift_px` (Camera::shift_px())
    // in the `dt_s` since the last frame, and trails fade in `fade_s`
    bool holds(double shift_px, double fade_s, double dt_s);

private:
    bool held = false;
};
