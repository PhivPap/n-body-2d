#include "Camera/Projection.hpp"

#include <algorithm>
#include <cmath>


double Projection::scale_at(Vec world) const {
    return kind == Kind::ORTHOGRAPHIC ? scale : scale / std::max(to_camera(world).z, near_m);
}

// The window's edges, grown by the margin, along x and then y. Inside the edge at window x = e, on
// its side `sign`, are the camera coordinates with sign (axis_px.x + scale x - e) >= 0 in
// orthographic, and in perspective, times the depth, sign (scale x + (axis_px.x - e) z) >= 0: a
// plane through the eye.
Frustum::Frustum(const Projection& projection, sf::Vector2<double> window_size,
        double margin_px) {
    using Vec = Projection::Vec;
    const bool perspective = projection.kind == Projection::Kind::PERSPECTIVE;
    const double s = projection.scale;
    const auto add = [this](Vec normal, double offset) {
        const double length = normal.length();
        planes[count++] = {normal / length, offset / length};
    };
    // Along x (`axis_px.x`, the edges at -margin and width + margin), then along y
    for (int axis = 0; axis < 2; axis++) {
        const double centre = axis == 0 ? projection.axis_px.x : projection.axis_px.y;
        const double size = axis == 0 ? window_size.x : window_size.y;
        const Vec along = axis == 0 ? Vec(1.0, 0.0, 0.0) : Vec(0.0, 1.0, 0.0);
        for (const double sign : {1.0, -1.0}) {
            const double edge = sign > 0.0 ? -margin_px : size + margin_px;
            if (perspective) {
                add(sign * (s * along + Vec(0.0, 0.0, centre - edge)), 0.0);
            }
            else {
                add(sign * along, sign * (edge - centre) / s);
            }
        }
    }
    if (perspective) {
        add({0.0, 0.0, 1.0}, projection.near_m);
    }
}

bool Frustum::reaches(Projection::Vec centre, double radius) const {
    for (uint32_t i = 0; i < count; i++) {
        if (planes[i].normal.dot(centre) - planes[i].offset < -radius) {
            return false;
        }
    }
    return true;
}

bool Frustum::contains(Projection::Vec centre, double radius) const {
    for (uint32_t i = 0; i < count; i++) {
        if (!(planes[i].normal.dot(centre) - planes[i].offset >= radius)) {
            return false;
        }
    }
    return true;
}
