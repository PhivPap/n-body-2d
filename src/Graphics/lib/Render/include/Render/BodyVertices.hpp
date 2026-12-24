#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <vector>

#include "Camera/Projection.hpp"
#include "SFML/Graphics/VertexArray.hpp"
#include "SFML/System/Vector2.hpp"
#include "SFML/System/Vector3.hpp"


// What a frame works out on the CPU for all of the bodies' vertices (BodyVertex.hpp), or from them

// Speed and Doppler: each body's velocity relative to `reference` into its vertex's texture
// coordinates (m/s), as the deposit shader reads them: its speed into x, or with `line_of_sight`
// its velocity along the line of sight at its position (Projection::line_of_sight()) into y,
// positive receding. Each in a vectorized loop that reads only what it needs: `positions` only
// for the line of sight in perspective (at 1M bodies, writing both took 0.71 ms, the speed alone
// 0.38 and the line of sight 0.59).
void write_velocities(sf::VertexArray& bodies, const Projection& projection,
        const sf::Vector3<double>* positions, const sf::Vector3<double>* velocities,
        sf::Vector3<double> reference, bool line_of_sight);

// Trail segments for the bodies of drawn groups (`group_visible`, by group index) that moved
// SEGMENT_MIN_PX to SEGMENT_MAX_PX since their `previous` positions, both ends within
// SEGMENT_GUARD_PX of the window's origin, but for those with a radius (BodyVertex::SIZED: theirs
// are the world trails): lines appended to `segments`, both ends with the body's colour and
// texture coordinates. `previous` then holds every body's position, hidden ones included, so a
// group shown again draws no line across where it went meanwhile.
void append_trail_segments(const sf::VertexArray& bodies,
        const std::array<uint8_t, 256>& group_visible, std::vector<sf::Vector2f>& previous,
        sf::VertexArray& segments);

// The VELOCITY_SCALE_QUANTILE of the speeds (with `line_of_sight`, of the line-of-sight speeds) in
// the texture coordinates of up to VELOCITY_SCALE_SAMPLES bodies spread evenly over the indices,
// of those drawn (`group_visible`, by group) inside the window; nullopt with fewer than
// VELOCITY_SCALE_MIN_SAMPLES, or than all of the bodies if there are fewer. `samples`: scratch
// space.
std::optional<float> velocity_quantile(const sf::VertexArray& bodies,
        const std::vector<uint8_t>& group_visible, sf::Vector2f window_size, bool line_of_sight,
        std::vector<float>& samples);
