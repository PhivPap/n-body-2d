#pragma once

#include "Camera/Projection.hpp"
#include "SFML/System/Vector2.hpp"


// An orbit camera in a z-up world: it looks at a target from a distance, from the azimuth `yaw`
// (from +x towards +y) and the elevation `pitch` (within [-90, 90] degrees), with a vertical field
// of view. The eye is at target + distance (cos pitch cos yaw, cos pitch sin yaw, sin pitch).
// Window right is (-sin yaw, cos yaw, 0), from the yaw alone, so that the poles aren't singular,
// and window down is forward x right. Orthographic projection has the same pose and the scale
// that perspective has at the target, so that switching between them keeps it. In double
// precision throughout.
class Camera {
public:
    struct View {
        Projection::Kind kind;
        Projection::Vec target;
        double distance_m;
        double yaw_rad;
        double pitch_rad;
        double fov_rad;  // vertical
    };

    // `initial`: what reset() returns to
    Camera(const View& initial, sf::Vector2<double> window_size);
    const View& view() const;
    sf::Vector2<double> window_size() const;
    // [px/m] at the target: the focal length over the distance, in either projection
    double target_scale() const;
    // The frame's: the view axis meets the window at its centre, and in perspective the near plane
    // is CAMERA_NEAR_FRACTION of the distance away
    Projection projection() const;

    // Turns the camera around the target by a drag of the cursor (px), CAMERA_TURN_RAD_PER_PX a
    // pixel: what is in front of the target follows it, and the pitch stops at the poles
    void orbit(sf::Vector2<double> drag_px);
    // Moves the target in the view plane by a drag of the cursor (px): what is under the cursor at
    // the target's depth follows it
    void pan(sf::Vector2<double> drag_px);
    // Dollies `steps` wheel steps towards the point under `cursor_px` at the target's depth (away
    // for negative steps): the distance and the target's offset from that point shrink
    // ZOOM_FACTOR times a step, so that what is under the cursor stays under it. False, and the
    // camera stays, if the distance would leave CAMERA_DISTANCE_RANGE.
    bool dolly(double steps, sf::Vector2<double> cursor_px);
    void move_target(Projection::Vec offset);  // the eye moves along
    void centre_on(Projection::Vec point);
    void top_view();  // looking down the z axis (pitch 90 degrees), keeping the yaw
    void reset();
    void set_projection(Projection::Kind kind);
    void resize(sf::Vector2<double> window_size);

private:
    View initial, current;
    sf::Vector2<double> size;

    double focal_px() const;
};
