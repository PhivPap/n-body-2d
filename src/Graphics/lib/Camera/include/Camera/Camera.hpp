#pragma once

#include "Camera/Projection.hpp"
#include "SFML/System/Vector2.hpp"


// An orbit camera in a z-up world: it looks at a target from a distance, from the azimuth `yaw`
// (from +x towards +y) and the elevation `pitch` (within [-90, 90] degrees), with a vertical field
// of view. The eye is at target + distance (cos pitch cos yaw, cos pitch sin yaw, sin pitch).
// Window right is (-sin yaw, cos yaw, 0), from the yaw alone, so that the poles aren't singular,
// and window down is forward x right, both turned about the view's axis by the `roll`, which is
// 0 until the camera is rolled (in flight). Orthographic projection has the same pose and the scale
// that perspective has at the target, so that switching between them keeps it. In double
// precision throughout, and the target's moves add up exactly: the rounding of its sums is kept
// apart, and where world coordinates can't place the eye precisely, the projection places it
// relative to the target with it, so that following a body or flying near one keeps its place on
// screen at any zoom, also far from the origin.
class Camera {
public:
    struct View {
        Projection::Kind kind;
        Projection::Vec target;  // to the precision of its coordinates
        double distance_m;
        double yaw_rad;
        double pitch_rad;
        double fov_rad;  // vertical
        // About the view's axis, counter-clockwise as seen from behind the camera, so that the
        // picture turns clockwise
        double roll_rad = 0.0;

        bool operator==(const View&) const = default;
    };

    // `initial`: what reset() returns to
    Camera(const View& initial, sf::Vector2<double> window_size);
    const View& view() const;
    sf::Vector2<double> window_size() const;
    // [px/m] at the target: the focal length over the distance, in either projection
    double target_scale() const;
    // The frame's: the view axis meets the window at its centre, positions are taken from the
    // target where world coordinates can't place the eye (CAMERA_ROUNDING_MAX_PX), and in
    // perspective the near plane is CAMERA_NEAR_FRACTION of the distance away
    Projection projection() const;
    // The target's offset from `point`, and the eye's, to the precision of their difference
    Projection::Vec target_offset(Projection::Vec point) const;
    Projection::Vec eye_offset(Projection::Vec point) const;
    // The distance at which a sphere of `radius_m` around the target spans FRAME_FILL of the
    // window's smaller side (its outline in perspective), within CAMERA_DISTANCE_RANGE
    double framing_distance(double radius_m) const;
    // How far, at most, the picture moved from the camera `from` to this one [px]: what `from`
    // showed at its target's depth at the window's centre and in its corners, and a corner as if
    // the distance's change had zoomed the picture (as it does in orthographic; about the eye in
    // perspective it changes nothing on screen, but the bodies' light is relative to it).
    // Infinite if one of those points is behind the near plane now.
    double shift_px(const Camera& from) const;

    // Turns the camera around the target by a drag of the cursor (px), CAMERA_TURN_RAD_PER_PX a
    // pixel: what is in front of the target follows it, and the pitch stops at the poles. A rolled
    // camera turns the way the drag goes on screen.
    void orbit(sf::Vector2<double> drag_px);
    // Turns the camera around its eye as orbit() turns it around the target: the view turns the
    // same way, and the target moves so that the eye stays put
    void look(sf::Vector2<double> drag_px);
    // Turns the camera about its eye to look along the unit vector `forward`, its target
    // `distance_m` away (within CAMERA_DISTANCE_RANGE): the eye stays, exactly, and so does the
    // roll; looking straight up or down keeps the yaw
    void aim(Projection::Vec forward, double distance_m);
    // Moves the target in the view plane by a drag of the cursor (px): what is under the cursor at
    // the target's depth follows it
    void pan(sf::Vector2<double> drag_px);
    // Dollies `steps` wheel steps towards the point under `cursor_px` at the target's depth (away
    // for negative steps): the distance and the target's offset from that point shrink
    // ZOOM_FACTOR times a step, so that what is under the cursor stays under it. False, and the
    // camera stays, if the distance would leave CAMERA_DISTANCE_RANGE.
    bool dolly(double steps, sf::Vector2<double> cursor_px);
    void move_target(Projection::Vec offset);  // the eye moves along
    // Moves the eye and the target together by an offset in camera coordinates: along window
    // right, window down and forward
    void translate(Projection::Vec camera_offset);
    void centre_on(Projection::Vec point);
    // Within CAMERA_DISTANCE_RANGE
    void set_distance(double distance_m);
    // Makes the distance `factor` times as long with the eye kept in place, exactly: the target
    // moves along the view's axis, so that perspective shows what it showed, also after the
    // distance went through its whole range and back. False, and the camera stays, if the
    // distance would leave CAMERA_DISTANCE_RANGE.
    bool scale_distance(double factor);
    // Rolls the camera about its view's axis by an angle, counter-clockwise as seen from behind
    // it: the target, the eye and what is at the window's centre stay
    void roll(double angle_rad);
    void top_view();  // looking down the z axis (pitch 90 degrees), keeping the yaw, unrolled
    void reset();
    void set_view(const View& view);  // exactly: reset() still returns to the initial one
    void set_projection(Projection::Kind kind);
    void resize(sf::Vector2<double> window_size);

private:
    View initial, current;
    // What rounding left out of current.target's sums: target + error is the target exactly, for
    // every move it added up
    Projection::Vec target_error{};
    sf::Vector2<double> size;

    double focal_px() const;
    // The unit vector from the target to the eye
    Projection::Vec eye_direction() const;
    void turn(sf::Vector2<double> drag_px);
    // Moves the target so that the eye is where it was at `direction_before` from the target,
    // `distance_before_m` away
    void keep_eye(Projection::Vec direction_before, double distance_before_m);
};
