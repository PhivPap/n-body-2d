#include "Render/Disc.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numbers>
#include <utility>

#include "Constants/Constants.hpp"


namespace Disc {
namespace {
constexpr double INF = std::numeric_limits<double>::infinity();

bool orthographic(const Projection& projection) {
    return projection.kind == Projection::Kind::ORTHOGRAPHIC;
}

// The range of x / z over a circle of radius r at (x, z) in a plane through the eye, between the
// lines from the eye that touch it (Mara and McGuire 2013, "2D Polyhedral Bounds of a Clipped,
// Perspective-Projected 3D Sphere"); unbounded where it reaches the eye's plane
std::pair<double, double> extent(double x, double z, double r) {
    if (z <= r) {
        return {-INF, INF};
    }
    const double tangent = std::sqrt(x * x + z * z - r * r);
    const double scale = 1.0 / (z * z - r * r);
    return {(x * z - r * tangent) * scale, (x * z + r * tangent) * scale};
}

// Where the line from the eye along unit `u` first meets the sphere, if in front of the eye
std::optional<double> near_hit(Vec u, Vec centre, double radius_m) {
    const double along = u.dot(centre);
    const Vec across = centre - along * u;  // from the line to the centre: no cancellation
    const double gap_sq = radius_m * radius_m - across.dot(across);
    if (!(gap_sq >= 0.0)) {
        return std::nullopt;
    }
    const double t = along - std::sqrt(gap_sq);
    return t > 0.0 ? std::optional(t) : std::nullopt;
}

// Orthographic: the depth where the line of sight at camera (x, y) first meets the sphere
std::optional<double> near_depth(double x, double y, Vec centre, double radius_m) {
    const double dx = x - centre.x, dy = y - centre.y;
    const double gap_sq = radius_m * radius_m - (dx * dx + dy * dy);
    if (!(gap_sq >= 0.0)) {
        return std::nullopt;
    }
    return centre.z - std::sqrt(gap_sq);
}
}  // namespace


double radius_px(const Projection& projection, Vec centre, double radius_m) {
    if (orthographic(projection)) {
        return radius_m * projection.scale;
    }
    // The tangent from the eye, squared
    const double tangent_sq = centre.dot(centre) - radius_m * radius_m;
    if (tangent_sq <= 0.0) {
        return INF;
    }
    return projection.scale * radius_m / std::sqrt(tangent_sq);  // NaN for what isn't a number
}

double splat_radius_px(const View& view) {
    return 0.5 * view.body_diameter_px;
}

Look look(const View& view, Vec centre, double radius_m) {
    if (!orthographic(view.projection) && centre.dot(centre) <= radius_m * radius_m) {
        return Look::INSIDE;
    }
    return radius_px(view.projection, centre, radius_m) > splat_radius_px(view)
                   ? Look::DISC
                   : Look::POINT;
}

double area_px(const Projection& projection, Vec centre, double radius_m) {
    constexpr double PI = std::numbers::pi;
    if (orthographic(projection)) {
        const double r = radius_m * projection.scale;
        return PI * (r * r + 1.0 / 12.0);
    }
    // 2 pi (1 - cos(alpha)), from sin(alpha)^2 without cancellation
    const double sin_sq = std::min(radius_m * radius_m / centre.dot(centre), 1.0);
    const double solid_angle = 2.0 * PI * sin_sq / (1.0 + std::sqrt(1.0 - sin_sq));
    return solid_angle * projection.scale * projection.scale + PI / 12.0;
}

double splat_area_px(const View& view) {
    if (view.body_diameter_px <= 1.0) {
        return 1.0;
    }
    const double r = splat_radius_px(view);
    return std::numbers::pi * (r * r + 1.0 / 12.0);
}

double light_per_px(const View& view, Vec centre, double radius_m) {
    return splat_area_px(view) / area_px(view.projection, centre, radius_m);
}

double trail_radius_px(const View& view, double radius_px) {
    constexpr double most = Constants::Graphics::TRAIL_WIDTH_MAX_PX / 2.0;
    return std::max(splat_radius_px(view), std::min(radius_px, most));
}

std::optional<Disc> make(const View& view, uint32_t index, Vec centre, double radius_m,
        sf::Vector2<double> window_size) {
    const Projection& projection = view.projection;
    if (look(view, centre, radius_m) != Look::DISC) {
        return std::nullopt;
    }
    sf::Vector2<double> lo, hi;
    if (orthographic(projection)) {
        const Vec w = projection.camera_to_window(centre);
        const double r = radius_m * projection.scale;
        lo = {w.x - r, w.y - r};
        hi = {w.x + r, w.y + r};
    }
    else {
        if (centre.z <= -radius_m) {  // behind the eye
            return std::nullopt;
        }
        const auto [x0, x1] = extent(centre.x, centre.z, radius_m);
        const auto [y0, y1] = extent(centre.y, centre.z, radius_m);
        const double f = projection.scale;
        lo = {projection.axis_px.x + f * x0, projection.axis_px.y + f * y0};
        hi = {projection.axis_px.x + f * x1, projection.axis_px.y + f * y1};
    }
    // With a pixel for the anti-aliased edge
    if (hi.x < -1.0 || hi.y < -1.0 || lo.x > window_size.x + 1.0 || lo.y > window_size.y + 1.0) {
        return std::nullopt;
    }
    return Disc{.index = index, .centre = centre, .radius_m = radius_m,
            .radius_px = radius_px(projection, centre, radius_m), .lo = lo, .hi = hi,
            .light_per_px = light_per_px(view, centre, radius_m)};
}

double distance(const Projection& projection, Vec point) {
    return orthographic(projection) ? point.z : std::sqrt(point.dot(point));
}

std::optional<double> hit(const Disc& disc, const Projection& projection,
        sf::Vector2<double> window_px) {
    const sf::Vector2<double> offset = (window_px - projection.axis_px) / projection.scale;
    if (orthographic(projection)) {
        return near_depth(offset.x, offset.y, disc.centre, disc.radius_m);
    }
    const Vec ray(offset.x, offset.y, 1.0);
    return near_hit(ray / std::sqrt(ray.dot(ray)), disc.centre, disc.radius_m);
}

bool hides(const Disc& disc, const Projection& projection, Vec point) {
    if (orthographic(projection)) {
        const std::optional<double> depth =
                near_depth(point.x, point.y, disc.centre, disc.radius_m);
        return depth && point.z > *depth;
    }
    const double d = std::sqrt(point.dot(point));
    const std::optional<double> t = near_hit(point / d, disc.centre, disc.radius_m);
    return t && *t < d;
}

void Batch::clear() {
    points.clear();
    quads.clear();
    indices.clear();
    data.clear();
    shadows.clear();
}

uint32_t Batch::size() const {
    return static_cast<uint32_t>(data.size() / DATA_TEXELS);
}

void append(Batch& batch, const Disc& disc, const sf::Vertex& body, const Projection& projection,
        const Cue::Depth& depth, sf::Vector2<double> window_size, bool lit) {
    const auto clip = [](double v, double size) {
        return static_cast<float>(std::clamp(v, -1.0, size + 1.0));
    };
    const float left = clip(disc.lo.x - 1.0, window_size.x),
                right = clip(disc.hi.x + 1.0, window_size.x),
                top = clip(disc.lo.y - 1.0, window_size.y),
                bottom = clip(disc.hi.y + 1.0, window_size.y);
    batch.indices.push_back(disc.index);
    sf::Vertex corner = body;
    for (const sf::Vector2f position : std::array<sf::Vector2f, 6>{{{left, top}, {right, top},
                 {left, bottom}, {right, top}, {right, bottom}, {left, bottom}}}) {
        corner.position = position;
        batch.quads.append(corner);
    }
    const Vec c = disc.centre;
    const auto light = static_cast<float>(disc.light_per_px);
    if (orthographic(projection)) {
        const Vec w = projection.camera_to_window(c);
        batch.data.emplace_back(static_cast<float>(w.x), static_cast<float>(w.y),
                static_cast<float>(disc.radius_px), 0.f);
        batch.data.emplace_back(static_cast<float>((c.z - depth.front_m) * depth.inverse_target),
                static_cast<float>(disc.radius_m * depth.inverse_target), light, 0.f);
    }
    else {
        const double d = std::sqrt(c.dot(c));
        const Vec u = c / d;
        batch.data.emplace_back(static_cast<float>(u.x), static_cast<float>(u.y),
                static_cast<float>(u.z), static_cast<float>(std::asin(disc.radius_m / d)));
        batch.data.emplace_back(static_cast<float>(d * depth.inverse_target),
                static_cast<float>(disc.radius_m * depth.inverse_target), light, 0.f);
    }
    batch.data.emplace_back(static_cast<float>(projection.axis_px.x),
            static_cast<float>(projection.axis_px.y), static_cast<float>(projection.scale),
            orthographic(projection) ? 1.f : 0.f);
    const Vec over_target = c * depth.inverse_target;
    batch.data.emplace_back(static_cast<float>(over_target.x), static_cast<float>(over_target.y),
            static_cast<float>(over_target.z), lit ? 1.f : 0.f);
}
}  // namespace Disc
