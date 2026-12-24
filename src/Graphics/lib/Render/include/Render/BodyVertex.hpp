#pragma once

#include <cstdint>

#include "Render/Cue.hpp"
#include "SFML/Graphics/Vertex.hpp"


// What a body's vertex holds besides its window position, for the renderer's deposit shader
// (shaders/deposit.vert): its render group in the colour's red channel, its highlight in bit 0 of
// the green one and its size cue's code (Cue::size_code()) in bits 1-7, its depth code
// (Cue::depth_code()) in the blue (high byte) and alpha (low byte) ones, its top bit flagging a
// body with a radius, and in its texture coordinates its speed (x, in the Speed mode) or its
// velocity along the line of sight (y, in Doppler), relative to the reference frame (m/s, see
// write_velocities()). A default vertex (white) decodes as group 255.
namespace BodyVertex {
constexpr uint8_t HIGHLIGHT = 1;  // selected, with the selection shown: drawn in SELECT_COLOR
// In the depth code, which leaves its top bit (a positive float's sign) free: a body with a radius,
// which the renderer draws apart from the others (Disc::Batch), so that its point here gives no
// light and the phosphor keeps none of it
constexpr uint16_t SIZED = 0x8000;

// Also clears the highlight and the cues (C = 1)
inline void set_group(sf::Vertex& vertex, uint8_t group) {
    vertex.color = sf::Color(group, Cue::SIZE_NEUTRAL << 1, Cue::DEPTH_NEUTRAL >> 8,
            Cue::DEPTH_NEUTRAL & 0xff);
}

inline uint8_t group(const sf::Vertex& vertex) {
    return vertex.color.r;
}

inline void set_highlight(sf::Vertex& vertex, bool highlight) {
    vertex.color.g = static_cast<uint8_t>(
            highlight ? vertex.color.g | HIGHLIGHT : vertex.color.g & ~HIGHLIGHT);
}

inline bool highlighted(const sf::Vertex& vertex) {
    return vertex.color.g & HIGHLIGHT;
}

// `code`: at most Cue::SIZE_CODE_MAX
inline void set_size(sf::Vertex& vertex, uint8_t code) {
    vertex.color.g = static_cast<uint8_t>((vertex.color.g & HIGHLIGHT) | code << 1);
}

inline uint8_t size(const sf::Vertex& vertex) {
    return vertex.color.g >> 1;
}

inline void set_depth(sf::Vertex& vertex, uint16_t code) {
    vertex.color.b = static_cast<uint8_t>(code >> 8);
    vertex.color.a = static_cast<uint8_t>(code);
}

inline uint16_t depth(const sf::Vertex& vertex) {
    return static_cast<uint16_t>(vertex.color.b << 8 | vertex.color.a);
}

inline bool sized(const sf::Vertex& vertex) {
    return depth(vertex) & SIZED;
}
}  // namespace BodyVertex
