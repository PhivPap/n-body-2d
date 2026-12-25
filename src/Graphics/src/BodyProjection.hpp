#pragma once

#include <algorithm>
#include <cstdint>
#include <limits>
#include <optional>
#include <vector>

#include "Camera/Projection.hpp"
#include "Constants/Constants.hpp"
#include "Render/BodyVertex.hpp"
#include "Render/Cue.hpp"
#include "SFML/Graphics/Vertex.hpp"
#include "SFML/Graphics/VertexArray.hpp"


// Scene's pass over every body, each frame: where they are in the window, and which are near the
// cursor

// The heaviest of the bodies offered to it, the nearest of equal masses
struct HeaviestBody {
    std::optional<uint32_t> index;
    double mass = -1.0;
    float distance_squared = 0.f;

    void offer(uint32_t i, double body_mass, float body_distance_squared) {
        if (body_mass > mass || (body_mass == mass && body_distance_squared < distance_squared)) {
            index = i;
            mass = body_mass;
            distance_squared = body_distance_squared;
        }
    }
};

// Offers `heaviest` the bodies begin..end whose vertices are within `radius` of `point`, of the
// render groups drawn (`group_visible`), that `shown` takes (those not behind a disc there)
template <typename Shown>
void find_bodies_near(HeaviestBody& heaviest, sf::Vector2f point, float radius,
        const sf::VertexArray& vertices, const double* mass,
        const std::vector<uint8_t>& group_visible, uint64_t begin, uint64_t end, Shown shown) {
    for (uint64_t i = begin; i < end; i++) {
        const float distance_squared = (vertices[i].position - point).lengthSquared();
        if (distance_squared < radius * radius && group_visible[BodyVertex::group(vertices[i])]
                && shown(static_cast<uint32_t>(i))) {
            heaviest.offer(static_cast<uint32_t>(i), mass[i], distance_squared);
        }
    }
}

// The window positions of `n` bodies through `projection`, of kind K, which stop OFF_SCREEN_PX out
// along x and y: bodies behind the near plane go there too (NaN, which the clamp from below takes
// to -OFF_SCREEN_PX). With DEPTH, each body's code of `depth` too (Cue.hpp): in perspective at its
// distance from the eye, in orthographic at its depth. Chunks of HOVER_CHUNK_SIZE bodies with one
// within sqrt(radius_squared) of `cursor` (none for a negative radius) are passed to `search`. Each
// chunk is projected one body per lane into arrays, tested against the cursor, then interleaved
// into the vertices: projected straight into them, GCC builds the interleaved pairs and works out
// the cursor test apart (at 1M bodies, 0.57 ms against 0.45 orthographic, 0.92 against 0.63 in
// perspective). Clamping, not selecting, what is stored keeps the float conversion out of a
// branch: a conversion may trap, and the loop wouldn't vectorize. Positions are taken from the
// projection's origin first only FROM_ORIGIN, where it isn't zero: that costs the pass 5%, and the
// same with the eye's coordinates added to the sums as FMAs (registers spill).
template <Projection::Kind K, bool FROM_ORIGIN, bool DEPTH, typename Search>
void project_bodies(const Projection& projection, const Cue::Depth& depth,
        const sf::Vector3<double>* positions, sf::Vertex* vertices, uint64_t n,
        sf::Vector2f cursor, float radius_squared, Search search) {
    using namespace Constants::Graphics;
    constexpr double NaN = std::numeric_limits<double>::quiet_NaN();
    // In camera coordinates, scaled
    const sf::Vector3<double> origin = projection.origin, eye = projection.eye,
                              right = projection.scale * projection.right,
                              down = projection.scale * projection.down;
    const sf::Vector3<double> forward = projection.forward;
    const sf::Vector2<double> axis = projection.axis_px;
    const double near_m = projection.near_m;
    alignas(64) float xs[HOVER_CHUNK_SIZE], ys[HOVER_CHUNK_SIZE];
    alignas(64) uint32_t codes[DEPTH ? HOVER_CHUNK_SIZE : 1];
    for (uint64_t begin = 0; begin < n; begin += HOVER_CHUNK_SIZE) {
        const uint64_t count = std::min(n - begin, HOVER_CHUNK_SIZE);
        const sf::Vector3<double>* chunk = positions + begin;
        for (uint64_t i = 0; i < count; i++) {
            const sf::Vector3<double> offset =
                    FROM_ORIGIN ? (chunk[i] - origin) - eye : chunk[i] - eye;
            double x = offset.dot(right), y = offset.dot(down);
            if constexpr (K == Projection::Kind::PERSPECTIVE) {
                // NaN behind the near plane: selecting between constants keeps the division, which
                // may trap, out of a branch
                const double depth = offset.dot(forward);
                const double hidden = depth >= near_m ? 0.0 : NaN;
                x = (x + hidden) / depth;
                y = (y + hidden) / depth;
            }
            xs[i] = std::min(OFF_SCREEN_PX,
                    std::max(-OFF_SCREEN_PX, static_cast<float>(x + axis.x)));
            ys[i] = std::min(OFF_SCREEN_PX,
                    std::max(-OFF_SCREEN_PX, static_cast<float>(y + axis.y)));
            if constexpr (DEPTH && K == Projection::Kind::PERSPECTIVE) {
                codes[i] = Cue::depth_bits(depth.ratio_sq(offset.dot(offset)));
            }
            else if constexpr (DEPTH) {
                codes[i] = Cue::depth_bits(depth.behind_sq(offset.dot(forward)));
            }
        }
        bool near = false;
        for (uint64_t i = 0; i < count; i++) {
            const float dx = xs[i] - cursor.x, dy = ys[i] - cursor.y;
            near |= dx * dx + dy * dy < radius_squared;
        }
        for (uint64_t i = 0; i < count; i++) {
            vertices[begin + i].position = {xs[i], ys[i]};
            if constexpr (DEPTH) {
                BodyVertex::set_depth(vertices[begin + i], static_cast<uint16_t>(codes[i]));
            }
        }
        if (near) {
            search(begin, begin + count);
        }
    }
}
