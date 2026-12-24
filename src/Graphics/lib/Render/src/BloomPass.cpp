#include "Render/BloomPass.hpp"

#include "Render/FloatTarget.hpp"


BloomPass::BloomPass() {
    using namespace Constants::Graphics;
    prefilter_shader.setUniform("threshold", BLOOM_THRESHOLD);
    prefilter_shader.setUniform("cap", BLOOM_CAP);
    prefilter_shader.setUniform("knee", BLOOM_KNEE);
}

void BloomPass::resize(sf::Vector2u size) {
    for (sf::RenderTexture& level : levels) {
        size = {(size.x + 1) / 2, (size.y + 1) / 2};
        resize_float_target(level, size);
        level.setSmooth(true);  // sampled bilinearly
    }
}

// The bloom pyramid: this frame's light above the threshold, downsampled level by level, then
// each level blurred into the next larger one, so that the first holds them all
void BloomPass::draw(const sf::RenderTexture& light, const HdrFrame& frame,
        const ExposurePass& exposure) {
    const auto pass = [](sf::RenderTexture& target, const sf::Shader& shader,
                              const sf::BlendMode& blend) {
        target.draw(sf::RectangleShape(sf::Vector2f(target.getSize())), drawn_with(shader, blend));
        target.display();
    };
    const auto set_sizes = [](sf::Shader& shader, const sf::RenderTexture& source,
                                   const sf::RenderTexture& target) {
        const sf::Vector2f source_size(source.getSize());
        shader.setUniform("source", source.getTexture());
        shader.setUniform("texel", sf::Glsl::Vec2(1.f / source_size.x, 1.f / source_size.y));
        shader.setUniform("target_size", sf::Glsl::Vec2(sf::Vector2f(target.getSize())));
    };
    const sf::Vector2f light_size(light.getSize());
    prefilter_shader.setUniform("image", light.getTexture());
    prefilter_shader.setUniform("image_texel",
            sf::Glsl::Vec2(1.f / light_size.x, 1.f / light_size.y));
    exposure.set_white_point(prefilter_shader, frame);
    pass(levels[0], prefilter_shader, sf::BlendNone);
    for (size_t k = 1; k < levels.size(); k++) {
        set_sizes(down_shader, levels[k - 1], levels[k]);
        pass(levels[k], down_shader, sf::BlendNone);
    }
    for (size_t k = levels.size() - 1; k > 0; k--) {
        set_sizes(up_shader, levels[k], levels[k - 1]);
        pass(levels[k - 1], up_shader, Blend::additive);
    }
}

sf::RenderTexture& BloomPass::glow() {
    return levels[0];
}
