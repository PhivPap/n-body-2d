#pragma once

#include <cstdint>

#include "Render/ExposurePass.hpp"
#include "Render/HdrFrame.hpp"
#include "Render/Shader.hpp"
#include "SFML/Graphics.hpp"


// A frame's light onto the window: the tone curve to the white point, the selection and what the
// other passes made of the light, by tonemap.frag
class TonemapPass {
public:
    // What it reads of the other passes, whose textures stay the same ones: the frame's light
    // (for its selection), that of the bodies with a radius alone, the world trails, the nearest
    // discs and the bloom
    struct Sources {
        const sf::Texture& deposits;
        const sf::Texture& sized;
        const sf::Texture& world_trails;
        const sf::Texture& nearest_discs;
        const sf::Texture& bloom;
    };

    explicit TonemapPass(const Sources& sources);
    // The frame that draw() shows from now on: `image`, its light or its trails (`trails`), with
    // world trails and the light of the bodies with a radius beside them (`world`), and with discs
    void prepare(const HdrFrame& frame, const ExposurePass& exposure, const sf::Texture& image,
            bool trails, bool world, bool discs);
    void draw(sf::RenderTarget& window) const;  // nothing before the first frame

private:
    static constexpr size_t DISCS = 1, WORLD = 2;  // the shaders' options

    ShaderVariants shaders{{"tonemap.frag"}, {"DISCS", "WORLD"}};
    const sf::Shader* shader = nullptr;  // the prepared frame's, and what it shows
    const sf::Texture* image = nullptr;
    uint32_t frame_count = 0;            // moves the dither
};
