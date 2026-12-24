#pragma once

#include <array>
#include <cstdint>
#include <span>
#include <vector>

#include "Render/ExposurePass.hpp"
#include "Render/HdrFrame.hpp"
#include "Render/LightShader.hpp"
#include "Render/RenderGroups.hpp"
#include "Render/Shader.hpp"
#include "SFML/Graphics.hpp"


// The trails of the bodies without a radius, a phosphor: each pixel holds the light it was given
// last and its age (trail.frag). Bodies that moved a pixel or more since the last frame also sweep
// their light along the line from where they were (segment.geom), so that their trails are as wide
// as they are and continuous at any speed.
class PhosphorPass {
public:
    // What the trails read: `deposits`, the frame's light, and `swept`, its trail segments; and
    // `nearest_discs` (DiscPass::nearest()), which hide the segments behind them
    PhosphorPass(const sf::Texture& deposits, const sf::Texture& swept,
            const sf::Texture& nearest_discs);
    void resize(sf::Vector2u size);  // the frames'; also resets the trails
    void reset();                    // and the next frame draws no trail segments
    void set_groups(std::span<const RenderGroup> groups);
    // Before the frame's first draw, in every frame: its trail segments, with `discs` or without
    void prepare(const sf::VertexArray& bodies, const HdrFrame& frame, bool discs);
    // The prepared frame's segments onto `swept`, then the trails with them and the deposits, by
    // the white point of the frame before: the trails' image (alpha: their age, see trail.frag)
    sf::RenderTexture& draw(const HdrFrame& frame, const ExposurePass& exposure,
            sf::RenderTexture& swept);

private:
    std::array<sf::RenderTexture, 2> trails;  // ping-pong: the previous frame's, this frame's
    uint32_t current = 0;                     // the trail buffer last drawn
    bool cleared = true;                      // the trails start anew
    std::array<uint8_t, 256> group_drawn{};   // per group index (any 8-bit one)
    std::vector<sf::Vector2f> previous;       // the bodies' positions last frame
    bool previous_valid = false;              // in this view, while trails run
    sf::VertexArray segments{sf::PrimitiveType::Lines};
    sf::VertexBuffer segment_buffer{sf::PrimitiveType::Lines, sf::VertexBuffer::Usage::Stream};
    LightShader segment_shaders;
    sf::Shader* segment_shader = nullptr;     // the prepared frame's
    sf::Shader trail_shader = load_shader({"trail.frag"});
};
