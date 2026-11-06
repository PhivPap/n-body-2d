#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <optional>
#include <utility>

#include "SFML/System/Vector2.hpp"
#include "SFML/System/Vector3.hpp"


// What a camera shows: world positions (m) to window pixels, in double precision. A position's
// camera coordinates are its offset from the eye along `right`, `down` and `forward`: window x and
// y grow with the first two from where the view axis meets the window, and the third is the
// position's depth. Perspective divides the first two by the depth and shows only what is in
// front of the near plane; orthographic scales them alike at every depth. Positions may be taken
// relative to an `origin` first, such as a camera's target, where the eye is then placed exactly:
// world coordinates round to their ulps (30 um at 1 AU), and an eye among them would too, while
// positions near the origin keep their offsets from it to the last bit at any zoom. A zero origin
// spares the bodies' loops the subtraction.
struct Projection {
    enum class Kind { PERSPECTIVE, ORTHOGRAPHIC };
    using Vec = sf::Vector3<double>;

    Kind kind;
    Vec origin{};                 // where positions are taken from
    Vec eye;                      // the camera, from `origin`; in orthographic, any point on the
                                  // view axis
    Vec right, down, forward;     // orthonormal, right x down = forward
    double scale;                 // perspective: the focal length [px]; orthographic: [px/m]
    sf::Vector2<double> axis_px;  // where the view axis meets the window
    double near_m;                // perspective: the nearest depth shown
    double reference_scale;       // [px/m] at the camera's target, which lays out orbits' dashes

    bool operator==(const Projection&) const = default;

    // A world displacement in camera coordinates
    Vec camera_offset(Vec offset) const {
        return {offset.dot(right), offset.dot(down), offset.dot(forward)};
    }

    Vec to_camera(Vec world) const {
        return camera_offset((world - origin) - eye);
    }

    // The eye in world coordinates, rounded to them
    Vec eye_position() const {
        return origin + eye;
    }

    // The window position (x, y) and the depth (z) of camera coordinates in front of the near plane
    Vec camera_to_window(Vec camera) const {
        const double k = kind == Kind::PERSPECTIVE ? scale / camera.z : scale;
        return {axis_px.x + k * camera.x, axis_px.y + k * camera.y, camera.z};
    }

    // The window position (x, y) and the depth (z) of a world position in front of the near plane
    Vec to_window(Vec world) const {
        return camera_to_window(to_camera(world));
    }

    // Whether a world position is in front of the near plane: every position is in orthographic
    bool in_front(Vec world) const {
        return kind == Kind::ORTHOGRAPHIC || to_camera(world).z >= near_m;
    }

    // The unit direction the camera sees a world position along: from the eye towards it in
    // perspective (zero at the eye), the view axis in orthographic
    Vec line_of_sight(Vec world) const {
        if (kind == Kind::ORTHOGRAPHIC) {
            return forward;
        }
        const Vec offset = (world - origin) - eye;
        return offset
               / std::sqrt(std::max(offset.lengthSquared(), std::numeric_limits<double>::min()));
    }

    // Pixels per metre at a world position's depth: the scale in orthographic, and in perspective
    // the focal length over the depth, or over the near depth for positions closer than that
    double scale_at(Vec world) const;
};

// What a projection shows in a window grown by a margin, as half-spaces in camera coordinates:
// in front of the near plane (perspective) and inside the window's four edges
class Frustum {
public:
    Frustum(const Projection& projection, sf::Vector2<double> window_size, double margin_px);
    // Whether a sphere in camera coordinates may reach it: false if the sphere is wholly outside
    // one of the half-spaces (a sphere near an edge of the frustum may pass without reaching it)
    bool reaches(Projection::Vec centre, double radius) const;
    // Whether a sphere in camera coordinates is wholly inside it
    bool contains(Projection::Vec centre, double radius) const;

private:
    struct Plane {
        Projection::Vec normal;  // unit, pointing inside
        double offset;           // inside where normal . p >= offset
    };

    std::array<Plane, 5> planes{};
    uint32_t count = 0;
};

// Liang-Barsky: the part t0..t1 of the segment a + t (b - a), 0 <= t <= 1, inside the box lo..hi,
// if any
inline std::optional<std::pair<double, double>> clip_segment(sf::Vector2<double> a,
        sf::Vector2<double> b, sf::Vector2<double> lo, sf::Vector2<double> hi) {
    const sf::Vector2<double> d = b - a;
    double t0 = 0.0, t1 = 1.0;
    // Keeps the part where p t <= q
    const auto keep = [&t0, &t1](double p, double q) {
        if (p == 0.0) {
            return q >= 0.0;
        }
        if (p < 0.0) {
            t0 = std::max(t0, q / p);
        }
        else {
            t1 = std::min(t1, q / p);
        }
        return t0 <= t1;
    };
    if (keep(-d.x, a.x - lo.x) && keep(d.x, hi.x - a.x) && keep(-d.y, a.y - lo.y)
            && keep(d.y, hi.y - a.y)) {
        return std::pair(t0, t1);
    }
    return std::nullopt;
}
