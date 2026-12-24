#pragma once

#include <array>

#include "Constants/Constants.hpp"
#include "Render/ExposurePass.hpp"
#include "Render/HdrFrame.hpp"
#include "Render/Shader.hpp"
#include "SFML/Graphics.hpp"


// Bloom, the glow around the brightest light: a frame's light above the threshold
// (bloom_prefilter.frag) at 1/2 to 1/2^BLOOM_LEVELS of its size (bloom_down.frag), then each level
// with the blurred smaller ones added (bloom_up.frag)
class BloomPass {
public:
    BloomPass();
    void resize(sf::Vector2u size);  // the light's
    // `light`: smooth, as it is sampled between pixels
    void draw(const sf::RenderTexture& light, const HdrFrame& frame, const ExposurePass& exposure);
    // At half the light's size, what the tone curve adds, times BLOOM_STRENGTH
    sf::RenderTexture& glow();

private:
    std::array<sf::RenderTexture, Constants::Graphics::BLOOM_LEVELS> levels;
    sf::Shader prefilter_shader = load_shader({"bloom_prefilter.frag"});
    sf::Shader down_shader = load_shader({"bloom_down.frag"});
    sf::Shader up_shader = load_shader({"bloom_up.frag"});
};
