#pragma once

#include <span>
#include <string_view>
#include <vector>

#include "Render/HdrFrame.hpp"
#include "Render/RenderGroups.hpp"
#include "Render/Shader.hpp"
#include "SFML/Graphics/Texture.hpp"


// A program that draws bodies' light. Each starts from deposit.vert, which works out a body's light
// from its vertex (BodyVertex), its render group, the colour mode and its cues, whatever spreads it
// over pixels then: splats, trail segments, world trails' segments or discs. In variants: for the
// modes that colour by velocity (VELOCITY), and for frames with discs, which hide what is behind
// them (DISCS).
class LightShader : public ShaderVariants {
public:
    static constexpr size_t VELOCITY = 1, DISCS = 2;  // its options

    // `files` and `always`: see ShaderVariants. `nearest_discs`: DiscPass::nearest(), or none for
    // the discs themselves, which have no DISCS variants and keep their colours when selected.
    LightShader(const std::vector<std::string_view>& files, const sf::Texture* nearest_discs,
            const std::vector<std::string_view>& always = {});
    void set_groups(std::span<const RenderGroup> groups);  // the style table
    // The variant for a frame, with `discs` or without, its light's uniforms set
    sf::Shader& prepare(const HdrFrame& frame, bool discs = false);
};

// How wide the frame's splats are, for the points and the trail segments, which are as wide
void set_splats(sf::Shader& shader, const HdrFrame& frame);
