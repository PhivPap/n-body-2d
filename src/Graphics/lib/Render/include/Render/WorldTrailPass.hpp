#pragma once

#include <span>

#include "Render/ExposurePass.hpp"
#include "Render/HdrFrame.hpp"
#include "Render/LightShader.hpp"
#include "Render/RenderGroups.hpp"
#include "SFML/Graphics.hpp"


// The world trails (WorldTrails), drawn anew every frame as the tonemap shows a trail of their
// lines' ages, for the tonemap to show the brighter of them and the phosphor (segment.frag's WORLD)
class WorldTrailPass {
public:
    explicit WorldTrailPass(const sf::Texture& nearest_discs);  // DiscPass::nearest()
    void resize(sf::Vector2u size);                             // the frames'
    void set_groups(std::span<const RenderGroup> groups);
    // The frame's WorldTrails::segments(), behind its `discs` or without
    void draw(const sf::VertexArray& segments, const HdrFrame& frame,
            const ExposurePass& exposure, bool discs);
    // Their light as shown (alpha: the selection's share of its level)
    sf::RenderTexture& image();

private:
    sf::RenderTexture trails;  // with a depth buffer
    LightShader shaders;
};
