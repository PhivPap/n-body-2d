#include "Render/BodyVertices.hpp"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <limits>

#include "Constants/Constants.hpp"
#include "Render/BodyVertex.hpp"
#include "Render/ToneMath.hpp"


namespace {
// write_velocities()'s speeds. No sf::Vector3::length() in these loops: it isn't inline, and
// unless LTO inlines it, the loop calls it for every body (scalar: 3.7 ms at 1M bodies).
void fill_speeds(const sf::Vector3<double>* velocities, sf::Vector3<double> reference,
        sf::Vertex* vertices, uint64_t n) {
    for (uint64_t i = 0; i < n; i++) {
        const sf::Vector3<double> v = velocities[i] - reference;
        vertices[i].texCoords.x = static_cast<float>(std::sqrt(v.dot(v)));
    }
}

// write_velocities()'s velocities along the lines of sight of a projection of kind K, from its
// origin only FROM_ORIGIN (see Projection::origin)
template <Projection::Kind K, bool FROM_ORIGIN>
void fill_receding(const Projection& projection, const sf::Vector3<double>* positions,
        const sf::Vector3<double>* velocities, sf::Vector3<double> reference,
        sf::Vertex* vertices, uint64_t n) {
    const sf::Vector3<double> origin = projection.origin, eye = projection.eye,
                              forward = projection.forward;
    for (uint64_t i = 0; i < n; i++) {
        const sf::Vector3<double> v = velocities[i] - reference;
        double receding = v.dot(forward);
        if constexpr (K == Projection::Kind::PERSPECTIVE) {  // Projection::line_of_sight()
            const sf::Vector3<double> offset =
                    FROM_ORIGIN ? (positions[i] - origin) - eye : positions[i] - eye;
            receding = v.dot(offset)
                       / std::sqrt(std::max(offset.dot(offset),
                               std::numeric_limits<double>::min()));
        }
        vertices[i].texCoords.y = static_cast<float>(receding);
    }
}
}  // namespace


void write_velocities(sf::VertexArray& bodies, const Projection& projection,
        const sf::Vector3<double>* positions, const sf::Vector3<double>* velocities,
        sf::Vector3<double> reference, bool line_of_sight) {
    using Kind = Projection::Kind;
    const uint64_t n = bodies.getVertexCount();
    if (n == 0) {
        return;
    }
    if (!line_of_sight) {
        fill_speeds(velocities, reference, &bodies[0], n);
    }
    else if (projection.kind == Kind::ORTHOGRAPHIC) {
        fill_receding<Kind::ORTHOGRAPHIC, false>(projection, positions, velocities, reference,
                &bodies[0], n);
    }
    else if (projection.origin != sf::Vector3<double>()) {
        fill_receding<Kind::PERSPECTIVE, true>(projection, positions, velocities, reference,
                &bodies[0], n);
    }
    else {
        fill_receding<Kind::PERSPECTIVE, false>(projection, positions, velocities, reference,
                &bodies[0], n);
    }
}


void append_trail_segments(const sf::VertexArray& bodies,
        const std::array<uint8_t, 256>& group_visible, std::vector<sf::Vector2f>& previous,
        sf::VertexArray& segments) {
    using namespace Constants::Graphics;
    assert(previous.size() == bodies.getVertexCount());
    // NaN and infinities fail too
    const auto guarded = [](sf::Vector2f pos) {
        return std::abs(pos.x) <= SEGMENT_GUARD_PX && std::abs(pos.y) <= SEGMENT_GUARD_PX;
    };
    for (size_t i = 0; i < previous.size(); i++) {
        const sf::Vertex& vertex = bodies[i];
        const sf::Vector2f from = previous[i];
        previous[i] = vertex.position;
        const float length_squared = (vertex.position - from).lengthSquared();
        if (group_visible[BodyVertex::group(vertex)] && !BodyVertex::sized(vertex) && guarded(from)
                && guarded(vertex.position) && length_squared >= SEGMENT_MIN_PX * SEGMENT_MIN_PX
                && length_squared <= SEGMENT_MAX_PX * SEGMENT_MAX_PX) {
            segments.append({from, vertex.color, vertex.texCoords});
            segments.append(vertex);
        }
    }
}


std::optional<float> velocity_quantile(const sf::VertexArray& bodies,
        const std::vector<uint8_t>& group_visible, sf::Vector2f window_size, bool line_of_sight,
        std::vector<float>& samples) {
    using namespace Constants::Graphics;
    const uint64_t n = bodies.getVertexCount();
    const uint64_t count = std::min<uint64_t>(n, VELOCITY_SCALE_SAMPLES);
    samples.clear();
    for (uint64_t k = 0; k < count; k++) {
        const sf::Vertex& vertex = bodies[k * n / count];
        const sf::Vector2f pos = vertex.position;
        if (group_visible[BodyVertex::group(vertex)] && pos.x >= 0.f && pos.y >= 0.f
                && pos.x < window_size.x && pos.y < window_size.y) {
            const float v = std::abs(line_of_sight ? vertex.texCoords.y : vertex.texCoords.x);
            if (std::isfinite(v)) {
                samples.push_back(v);
            }
        }
    }
    // Systems of fewer bodies (three suns) need all of them
    if (samples.empty() || samples.size() < std::min<uint64_t>(count, VELOCITY_SCALE_MIN_SAMPLES)) {
        return std::nullopt;
    }
    return ToneMath::quantile(samples, VELOCITY_SCALE_QUANTILE);
}
